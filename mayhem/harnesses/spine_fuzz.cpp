// libFuzzer harness for the Spine runtimes vendored in native/cocos/editor-support/spine/{3.8,4.2}.
//
// One source, built six ways (build.sh): -DSPINE_42 selects the 4.2 runtime (the two trees
// define the same symbols, so each version is its own binary), and SPINE_FMT selects the input:
//   SPINE_FMT_JSON    SkeletonJson::readSkeletonData   (skeleton .json, what the engine loads
//                     for a JSON Spine asset)
//   SPINE_FMT_BINARY  SkeletonBinary::readSkeletonData (skeleton .skel). Not built as a target:
//                     SkeletonBinary reads without any bounds check (readByte), so every
//                     truncated input, including libFuzzer's first one-byte input, overflows.
//   SPINE_FMT_ATLAS   Atlas(data, length, dir, loader) (texture atlas .atlas text)
//
// The skeleton targets attach skins through the runtime's own AtlasAttachmentLoader over a
// fixed in-memory atlas (regions "a", "b", "c", "head", "body"), exactly as the engine does
// for an asset + atlas pair. A skeleton that loads is then posed and animated for a few
// steps (Skeleton + AnimationState), which is what the engine does with it next.
//
// State kept across inputs: the fixed atlas (read-only after construction) and the spine
// extension singleton (an allocator, stateless). Everything built from the input is freed
// before returning.
#include <spine/spine.h>

#if defined(SPINE_FMT_JSON)
#include "json/document.h"  // rapidjson (Debian rapidjson-dev), only to check well-formedness
#endif

#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <vector>

namespace spine {
SpineExtension *getDefaultExtension() { return new DefaultSpineExtension(); }
}  // namespace spine

using namespace spine;

namespace {

class NullTextureLoader : public TextureLoader {
public:
    void load(AtlasPage &page, const String &path) override {
        (void)path;
        page.width = 64;
        page.height = 64;
    }
    void unload(void *texture) override { (void)texture; }
};

const char kFixedAtlas[] =
    "page.png\n"
    "size: 64,64\n"
    "format: RGBA8888\n"
    "filter: Linear,Linear\n"
    "repeat: none\n"
    "a\n  rotate: false\n  xy: 0, 0\n  size: 16, 16\n  orig: 16, 16\n  offset: 0, 0\n  index: -1\n"
    "b\n  rotate: true\n  xy: 16, 0\n  size: 16, 16\n  orig: 16, 16\n  offset: 0, 0\n  index: -1\n"
    "c\n  rotate: false\n  xy: 32, 0\n  size: 16, 16\n  orig: 16, 16\n  offset: 0, 0\n  index: -1\n"
    "head\n  rotate: false\n  xy: 0, 16\n  size: 32, 32\n  orig: 32, 32\n  offset: 0, 0\n  index: -1\n"
    "body\n  rotate: false\n  xy: 32, 16\n  size: 32, 32\n  orig: 32, 32\n  offset: 0, 0\n  index: -1\n";

NullTextureLoader gLoader;

#if !defined(SPINE_FMT_ATLAS)
Atlas *fixedAtlas() {
    static Atlas *atlas = new Atlas(kFixedAtlas, (int)strlen(kFixedAtlas), "", &gLoader);
    return atlas;
}

void exercise(SkeletonData *data) {
    Skeleton skeleton(data);
    skeleton.setToSetupPose();
    Vector<Skin *> &skins = data->getSkins();
    if (skins.size() > 0) skeleton.setSkin(skins[skins.size() - 1]);
    skeleton.setSlotsToSetupPose();
    AnimationStateData stateData(data);
    AnimationState state(&stateData);
    Vector<Animation *> &anims = data->getAnimations();
    for (size_t i = 0; i < anims.size() && i < 4; i++) {
        state.addAnimation(i, anims[i], true, 0);
    }
    for (int step = 0; step < 4; step++) {
        state.update(0.1f);
        state.apply(skeleton);
#if defined(SPINE_42)
        skeleton.update(0.1f);
        skeleton.updateWorldTransform(Physics_Update);
#else
        skeleton.updateWorldTransform();
#endif
    }
}
#endif

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    if (size > (1u << 20)) return -1;  // the readers take an int length
    // An empty asset file is not a skeleton: the engine's loaders read assets the editor exported,
    // and every reader here dereferences its first bytes unconditionally (an empty input would be
    // the same trivial over-read on every run, before libFuzzer can start). Non-empty inputs,
    // however short or malformed, all go to the parser.
    if (size == 0) return -1;
#if defined(SPINE_FMT_JSON)
    // readSkeletonData(const char*) takes a NUL-terminated document (the engine passes the
    // loaded file as a C string).
    std::vector<char> text(data, data + size);
    text.push_back('\0');
    // Gate: the text must parse as one JSON value whose root is an object. Why, per runtime:
    //  - 4.2 (built with asserts): spine::Json::Json(const char*) asserts right after parseValue
    //    (Json.cpp: `assert(value)`), so malformed text aborts there by design (debug builds
    //    report parse errors with assert). spine::Json has no public non-asserting parse entry
    //    to ask first.
    //  - 3.8 (built with NDEBUG, build.sh): the assert is compiled out, but readSkeletonData then
    //    dereferences the missing root unconditionally (SkeletonJson.cpp:160), so even "\n"
    //    crashes: the same one-line NULL dereference on libFuzzer's first input, every run.
    //  - Both: a skeleton document is a JSON object. readSkeletonData reads its sections as
    //    named members of the root (`Json::getItem(root, "bones")`, then `bones->_size`;
    //    4.2 SkeletonJson.cpp:174-175, 3.8 :159-160) without checking the root's type, and
    //    Json::getItem walks `object->_child`. A scalar or array root (`9`, `""`, `[]`, `0\n`)
    //    is not a skeleton file, and would crash there on the first few mutations of every run.
    // rapidjson approximates spine::Json's acceptance. kParseStopWhenDoneFlag accepts trailing
    // text after the value, as parseValue does (it never looks past the value). Intended,
    // known mismatch: the few inputs spine::Json's hand-written parser accepts and rapidjson
    // still rejects (e.g. odd number forms) do not reach the reader.
    {
        rapidjson::Document doc;
        doc.Parse<rapidjson::kParseStopWhenDoneFlag>(text.data());
        if (doc.HasParseError() || !doc.IsObject()) return -1;
    }
    SkeletonJson json(fixedAtlas());
    SkeletonData *sd = json.readSkeletonData(text.data());
    if (sd) {
        exercise(sd);
        delete sd;
    }
#elif defined(SPINE_FMT_BINARY)
    // Copy so the reader sees a heap buffer of exactly `size` bytes (ASan catches over-reads).
    unsigned char *buf = (unsigned char *)malloc(size ? size : 1);
    if (size) memcpy(buf, data, size);
    SkeletonBinary binary(fixedAtlas());
    SkeletonData *sd = binary.readSkeletonData(buf, (int)size);
    if (sd) {
        exercise(sd);
        delete sd;
    }
    free(buf);
#elif defined(SPINE_FMT_ATLAS)
    char *buf = (char *)malloc(size ? size : 1);
    if (size) memcpy(buf, data, size);
    {
        Atlas atlas(buf, (int)size, "", &gLoader);
        Vector<AtlasPage *> &pages = atlas.getPages();
        (void)pages.size();
        atlas.findRegion("a");
        atlas.findRegion("head");
    }
    free(buf);
#else
#error "define SPINE_FMT_JSON, SPINE_FMT_BINARY or SPINE_FMT_ATLAS"
#endif
    return 0;
}
