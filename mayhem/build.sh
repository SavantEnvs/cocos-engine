#!/usr/bin/env bash
#
# mayhem/build.sh — build cocos-engine's fuzz harnesses and the functional self-test.
#
# The engine's own CMake build pulls in V8, GFX backends and SDL from cocos-engine-external, so
# it cannot run offline here. The untrusted-asset parsers fuzzed here (the vendored Spine 3.8 /
# 4.2 runtimes and DragonBones) are self-contained, so they are compiled directly from
# native/cocos/editor-support into static archives with the fuzz flags, and every harness
# links against them. Outputs: /mayhem/mayhem/out (gitignored via mayhem/.gitignore).
set -euo pipefail
[ -n "${SOURCE_DATE_EPOCH:-}" ] || unset SOURCE_DATE_EPOCH
: "${SANITIZER_FLAGS=-fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer}"
: "${DEBUG_FLAGS:=-g -gdwarf-3}"
: "${CC:=clang}" ; : "${CXX:=clang++}" ; : "${LIB_FUZZING_ENGINE:=-fsanitize=fuzzer}"
: "${MAYHEM_JOBS:=$(nproc)}"
: "${COVERAGE_FLAGS=}"
export SANITIZER_FLAGS DEBUG_FLAGS CC CXX LIB_FUZZING_ENGINE MAYHEM_JOBS COVERAGE_FLAGS

SRC="${SRC:-/mayhem}"
cd "$SRC"
ES="$SRC/native/cocos/editor-support"
OUT="$SRC/mayhem/out"
mkdir -p "$OUT"

# UBSan's pointer-overflow check is relaxed (only that check; ASan and the rest of UBSan stay
# on and halting): rapidjson 1.1.0's internal::Stack::Reserve computes `stackTop_ + n` on its
# initially-null stack (json/internal/stack.h:117, fixed upstream after 1.1.0), which fires on
# the first parse of every input and would stop all JSON targets before they fuzz.
FUZZ_CXXFLAGS="-std=c++17 -O1 $SANITIZER_FLAGS -fno-sanitize=pointer-overflow -fsanitize=fuzzer-no-link $DEBUG_FLAGS"

# compile_lib <archive> <objdir> <flags> <sources...>: compile each source to an object and
# archive them. Idempotent: objects are rebuilt every run (cheap, keeps flags in sync).
compile_lib() {
  local lib="$1" objdir="$2" flags="$3"; shift 3
  rm -rf "$objdir"; mkdir -p "$objdir"
  printf '%s\n' "$@" | xargs -P "$MAYHEM_JOBS" -I{} sh -c \
    'f="$1"; o="$2/$(echo "$f" | sed "s|/|_|g").o"; '"$CXX"' '"$flags"' -c "$f" -o "$o"' _ {} "$objdir"
  rm -f "$lib"
  ar rcs "$lib" "$objdir"/*.o
}

# LeakSanitizer off for every ASan binary (SPEC §6.2 item 15).
$CXX $SANITIZER_FLAGS $DEBUG_FLAGS -c "$SRC/mayhem/lsan_off.cc" -o "$OUT/lsan_off.o"
$CC $SANITIZER_FLAGS $DEBUG_FLAGS -c "$STANDALONE_FUZZ_MAIN" -o "$OUT/standalone_main.o"

# rapidjson (Debian rapidjson-dev) is included as "json/document.h" (the cocos-engine-external
# layout used by DragonBones); the Spine JSON harness uses it for its well-formedness check.
mkdir -p "$OUT/inc"
ln -sfn /usr/include/rapidjson "$OUT/inc/json"

# ---- Spine runtimes (3.8 and 4.2 define the same symbols: one archive + binaries per version)
for v in 3.8 4.2; do
  tag="${v/./}"
  # Spine 3.8's text readers check their input with assert() (Atlas.cpp: `assert(tupleVal == 2)`,
  # `assert(count)`; Json.cpp), so a debug build aborts on nearly every mutated atlas before any
  # memory error can show. The engine ships release builds (CMake Release defines NDEBUG), where
  # those asserts are compiled out and the reader runs on: build the 3.8 runtime the same way.
  ndebug=""; [ "$v" = 3.8 ] && ndebug="-DNDEBUG"
  compile_lib "$OUT/libspine$tag.a" "$OUT/obj-spine$tag" "$FUZZ_CXXFLAGS $ndebug -I$ES/spine/$v" \
    $(ls "$ES/spine/$v/spine/"*.cpp)
  vdef=""; [ "$v" = 4.2 ] && vdef="-DSPINE_42"
  # No 3.8 atlas target: upstream's 3.8 Atlas reader dereferences NULL at end of input
  # (Atlas.cpp:270 beginPast via readTuple) on two-byte inputs such as "+\n", so it fails
  # Mayhem's empty-corpus startup probe every run. The 4.2 atlas target covers the format.
  fmts="json atlas"; [ "$v" = 3.8 ] && fmts="json"
  for fmt in $fmts; do
    FMT=$(echo "$fmt" | tr a-z A-Z)
    name="spine${tag}_${fmt}_fuzz"
    $CXX $FUZZ_CXXFLAGS $vdef -DSPINE_FMT_$FMT -I"$ES/spine/$v" -I"$OUT/inc" -c "$SRC/mayhem/harnesses/spine_fuzz.cpp" -o "$OUT/$name.o"
    $CXX $SANITIZER_FLAGS $DEBUG_FLAGS $LIB_FUZZING_ENGINE "$OUT/$name.o" "$OUT/lsan_off.o" "$OUT/libspine$tag.a" -o "$OUT/$name"
    $CXX $SANITIZER_FLAGS $DEBUG_FLAGS "$OUT/$name.o" "$OUT/standalone_main.o" "$OUT/lsan_off.o" "$OUT/libspine$tag.a" -o "$OUT/$name-standalone"
  done
done

# ---- DragonBones (JSON + binary .dbbin). rapidjson comes from Debian's rapidjson-dev; the
# sources include it as "json/document.h" (cocos-engine-external layout), so point a json/
# symlink at it. The real MiddlewareManager.h drags in the V8 bindings; a shim stands in.
DB_INC="-I$SRC/mayhem/harnesses/dbshim -I$ES/dragonbones -I$OUT/inc -I$SRC/native/cocos -I$SRC/native"
compile_lib "$OUT/libdragonbones.a" "$OUT/obj-dragonbones" "$FUZZ_CXXFLAGS $DB_INC" \
  $(find "$ES/dragonbones" -name '*.cpp' ! -path '*/model/DisplayData.cpp' | sort)
# model/DisplayData.cpp alone has UBSan's bool check relaxed: VerticesData's constructor leaves
# `bool isShared` uninitialized and the first clear() of every new MeshDisplayData reads it
# (DisplayData.cpp:12; harmless there, weight is still nullptr), so every skeleton with a mesh
# would stop at that load and the mesh/weight parsing behind it would never be fuzzed.
$CXX $FUZZ_CXXFLAGS -fno-sanitize=bool $DB_INC -c "$ES/dragonbones/model/DisplayData.cpp" -o "$OUT/obj-dragonbones/DisplayData.o"
ar rcs "$OUT/libdragonbones.a" "$OUT/obj-dragonbones/DisplayData.o"
for fmt in json binary; do
  FMT=$(echo "$fmt" | tr a-z A-Z)
  name="dragonbones_${fmt}_fuzz"
  $CXX $FUZZ_CXXFLAGS $DB_INC -DDB_FMT_$FMT -c "$SRC/mayhem/harnesses/dragonbones_fuzz.cpp" -o "$OUT/$name.o"
  $CXX $SANITIZER_FLAGS $DEBUG_FLAGS $LIB_FUZZING_ENGINE "$OUT/$name.o" "$OUT/lsan_off.o" "$OUT/libdragonbones.a" -o "$OUT/$name"
  $CXX $SANITIZER_FLAGS $DEBUG_FLAGS "$OUT/$name.o" "$OUT/standalone_main.o" "$OUT/lsan_off.o" "$OUT/libdragonbones.a" -o "$OUT/$name-standalone"
done

# ---- WAV reader (audio/common/utils/tinysndfile.cpp + primitives.cpp, used by AudioDecoderWav).
# A shim base/Log.h stands in for the engine logger (the real one needs the boost-based
# container layer from cocos-engine-external); it only provides the CC_LOG_* macros.
WAV_INC="-I$SRC/mayhem/harnesses/wavshim -I$SRC/native/cocos -I$SRC/native"
compile_lib "$OUT/libwav.a" "$OUT/obj-wav" "$FUZZ_CXXFLAGS $WAV_INC" \
  "$SRC/native/cocos/audio/common/utils/tinysndfile.cpp"
# primitives.cpp alone has UBSan's shift-base check relaxed: its 8-bit PCM conversion
# (memcpy_to_i16_from_u8, `int16_t(x - 0x80) << 8`) left-shifts negative samples by design,
# which fires on every 8-bit WAV and would hide the rest of the reader. Everything else stays on.
$CXX $FUZZ_CXXFLAGS -fno-sanitize=shift-base $WAV_INC -c "$SRC/native/cocos/audio/common/utils/primitives.cpp" -o "$OUT/obj-wav/primitives.o"
ar rcs "$OUT/libwav.a" "$OUT/obj-wav/primitives.o"
$CXX $FUZZ_CXXFLAGS $WAV_INC -c "$SRC/mayhem/harnesses/wav_fuzz.cpp" -o "$OUT/wav_fuzz.o"
$CXX $SANITIZER_FLAGS $DEBUG_FLAGS $LIB_FUZZING_ENGINE "$OUT/wav_fuzz.o" "$OUT/lsan_off.o" "$OUT/libwav.a" -o "$OUT/wav_fuzz"
$CXX $SANITIZER_FLAGS $DEBUG_FLAGS "$OUT/wav_fuzz.o" "$OUT/standalone_main.o" "$OUT/lsan_off.o" "$OUT/libwav.a" -o "$OUT/wav_fuzz-standalone"

# ---- Functional self-test: the Spine runtimes built with NORMAL flags (no sanitizers), driven
# by a known-answer program over committed fixtures (mayhem/test.sh compares its output).
for v in 3.8 4.2; do
  tag="${v/./}"
  vdef=""; [ "$v" = 4.2 ] && vdef="-DSPINE_42"
  compile_lib "$OUT/libspine${tag}_plain.a" "$OUT/obj-spine${tag}-plain" "-std=c++17 -O1 $COVERAGE_FLAGS -I$ES/spine/$v" \
    $(ls "$ES/spine/$v/spine/"*.cpp)
  $CXX -std=c++17 -O1 $COVERAGE_FLAGS $vdef -I"$ES/spine/$v" "$SRC/mayhem/harnesses/spine_selftest.cpp" \
    "$OUT/libspine${tag}_plain.a" -o "$OUT/spine${tag}_selftest"
done
echo "build.sh: done"
