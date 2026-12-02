// libFuzzer harness for the DragonBones data parsers in native/cocos/editor-support/dragonbones.
//
// Built twice (build.sh):
//   DB_FMT_JSON    JSONDataParser::parseDragonBonesData — a *_ske.json skeleton, as
//                  CCFactory::parseDragonBonesDataByPath loads a .json file (as a C string).
//   DB_FMT_BINARY  BinaryDataParser::parseDragonBonesData — a .dbbin skeleton. The engine
//                  reaches this parser only through BaseFactory::parseDragonBonesData, which
//                  dispatches to it iff the data starts with "DBDT"; the harness applies the
//                  same dispatch and rejects other inputs (they go to the JSON target).
// After the skeleton, the texture atlases embedded in it are drained the way
// BaseFactory::parseDragonBonesData does (parseTextureAtlasData(nullptr, ...) until false).
//
// State: DragonBones pools objects globally; every object built from an input is returned to
// the pool and BaseObject::clearPool() empties it before returning, so nothing carries over.
#include "DragonBonesHeaders.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <vector>

DRAGONBONES_NAMESPACE_BEGIN
class FuzzTextureData : public TextureData {
    BIND_CLASS_TYPE_B(FuzzTextureData);

public:
    FuzzTextureData() { _onClear(); }
    virtual ~FuzzTextureData() { _onClear(); }
};

class FuzzTextureAtlasData : public TextureAtlasData {
    BIND_CLASS_TYPE_B(FuzzTextureAtlasData);

public:
    FuzzTextureAtlasData() { _onClear(); }
    virtual ~FuzzTextureAtlasData() { _onClear(); }
    TextureData *createTexture() const override { return BaseObject::borrowObject<FuzzTextureData>(); }
};
DRAGONBONES_NAMESPACE_END

using namespace dragonBones;

namespace {
// DataParser::DATA_VERSIONS (protected): read it through a subclass.
struct VersionList : JSONDataParser {
    static const std::vector<std::string> &get() { return DATA_VERSIONS; }
};

bool supportedVersion(const rapidjson::Value &root) {
    for (const char *key : {"version", "compatibleVersion"}) {
        auto it = root.FindMember(key);
        if (it == root.MemberEnd() || !it->value.IsString()) continue;
        for (const auto &v : VersionList::get())
            if (v == it->value.GetString()) return true;
    }
    return false;
}
}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    if (size > (1u << 20)) return -1;
    // An empty asset file is not a skeleton: the engine's loaders read assets the editor exported,
    // and every reader here dereferences its first bytes unconditionally (an empty input would be
    // the same trivial over-read on every run, before libFuzzer can start). Non-empty inputs,
    // however short or malformed, all go to the parser.
    if (size == 0) return -1;
#if defined(DB_FMT_JSON)
    JSONDataParser parser;
    std::vector<char> buf(data, data + size);
    buf.push_back('\0');  // the JSON parser takes a NUL-terminated document
    // Precondition of JSONDataParser::_parseDragonBonesData: the document root is a JSON
    // object (it starts with rawData.HasMember(...), and rapidjson asserts IsObject() there).
    // Parse with the same rapidjson the parser uses and reject other documents; everything
    // below the root (member types, values) is left to the parser.
    {
        rapidjson::Document doc;
        doc.Parse(buf.data());
        if (doc.HasParseError() || !doc.IsObject()) return -1;
        // _parseDragonBonesData accepts only data whose "version" or "compatibleVersion" is
        // one of DataParser::DATA_VERSIONS and DRAGONBONES_ASSERTs (aborts) otherwise; that
        // assert is its "unsupported version" error report, so such data is rejected here.
        if (!supportedVersion(doc)) return -1;
    }
#elif defined(DB_FMT_BINARY)
    BinaryDataParser parser;
    // BaseFactory::parseDragonBonesData sends only "DBDT"-tagged data here.
    if (size < 4 || memcmp(data, "DBDT", 4) != 0) return -1;
    // The binary format's JSON header goes to the same _parseDragonBonesData as the JSON
    // target, so the same two preconditions apply (root is an object; version supported).
    // Checked only when the header length fits the input: a length running past the end is
    // left to the parser (BinaryDataParser.cpp:191 trusts it; that over-read is a finding).
    if (size >= 12) {
        uint32_t hl;
        memcpy(&hl, data + 8, 4);
        if (hl <= size - 12) {
            rapidjson::Document doc;
            doc.Parse((const char *)data + 12, hl);
            if (doc.HasParseError() || !doc.IsObject() || !supportedVersion(doc)) return -1;
        }
    }
    // Exactly `size` bytes on the heap, like the cc::Data buffer the engine passes.
    std::vector<char> buf(data, data + size);
#else
#error "define DB_FMT_JSON or DB_FMT_BINARY"
#endif
    DragonBonesData *db = parser.parseDragonBonesData(buf.data(), 1.0f);
    while (true) {
        auto *atlas = BaseObject::borrowObject<FuzzTextureAtlasData>();
        if (parser.parseTextureAtlasData(nullptr, *atlas, 1.0f)) {
            for (auto &kv : atlas->textures) (void)kv.second->region.width;
            atlas->returnToPool();
        } else {
            atlas->returnToPool();
            break;
        }
    }
    if (db != nullptr) {
        for (const auto &name : db->getArmatureNames()) (void)db->getArmature(name);
#if defined(DB_FMT_BINARY)
        db->binary = nullptr;  // the buffer belongs to the harness, not the data object
#endif
        db->returnToPool();
    }
    BaseObject::clearPool();
    return 0;
}
