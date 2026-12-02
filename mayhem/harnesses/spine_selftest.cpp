// Known-answer self-test for the vendored Spine runtime (built with normal flags by build.sh).
// Usage: spineXX_selftest <file.atlas> <skeleton.json>
// Prints the parsed atlas regions, the skeleton structure, and bone world transforms after
// posing the skeleton at fixed animation times; mayhem/test.sh diffs this against golden output.
#include <spine/spine.h>

#include <stdio.h>
#include <stdlib.h>
#include <string>

namespace spine {
SpineExtension *getDefaultExtension() { return new DefaultSpineExtension(); }
}  // namespace spine

using namespace spine;

class NullTextureLoader : public TextureLoader {
public:
    void load(AtlasPage &page, const String &path) override {
        (void)path;
        page.width = 64;
        page.height = 64;
    }
    void unload(void *texture) override { (void)texture; }
};

static std::string slurp(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) { fprintf(stderr, "cannot open %s\n", path); exit(2); }
    std::string s;
    char buf[4096];
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) s.append(buf, n);
    fclose(f);
    return s;
}

int main(int argc, char **argv) {
    if (argc != 3) { fprintf(stderr, "usage: %s atlas json\n", argv[0]); return 2; }
    std::string atlasText = slurp(argv[1]);
    std::string jsonText = slurp(argv[2]);
    NullTextureLoader loader;
    Atlas atlas(atlasText.c_str(), (int)atlasText.size(), "", &loader);
    printf("pages %d\n", (int)atlas.getPages().size());
    const char *names[] = {"body", "head", "missing"};
    for (const char *n : names) {
        AtlasRegion *r = atlas.findRegion(n);
        if (!r) { printf("region %s none\n", n); continue; }
        printf("region %s %d %d %d %d u=%.4f v=%.4f u2=%.4f v2=%.4f\n", n, r->x, r->y, r->width, r->height,
               r->u, r->v, r->u2, r->v2);
    }
    SkeletonJson json(&atlas);
    SkeletonData *sd = json.readSkeletonData(jsonText.c_str());
    if (!sd) { printf("error %s\n", json.getError().buffer()); return 1; }
    printf("version %s bones %d slots %d skins %d events %d animations %d\n", sd->getVersion().buffer(),
           (int)sd->getBones().size(), (int)sd->getSlots().size(), (int)sd->getSkins().size(),
           (int)sd->getEvents().size(), (int)sd->getAnimations().size());
    for (size_t i = 0; i < sd->getAnimations().size(); i++) {
        Animation *a = sd->getAnimations()[i];
        printf("animation %s duration %.3f timelines %d\n", a->getName().buffer(), a->getDuration(),
               (int)a->getTimelines().size());
    }
    {
        Skeleton skeleton(sd);
        skeleton.setToSetupPose();
        AnimationStateData stateData(sd);
        AnimationState state(&stateData);
        state.setAnimation(0, "nod", true);
        state.setAnimation(1, "walk", false);
        for (int step = 0; step <= 3; step++) {
            state.apply(skeleton);
#if defined(SPINE_42)
            skeleton.updateWorldTransform(Physics_Update);
#else
            skeleton.updateWorldTransform();
#endif
            for (size_t i = 0; i < skeleton.getBones().size(); i++) {
                Bone *b = skeleton.getBones()[i];
                printf("t%d bone %s world %.3f %.3f rot %.3f\n", step, b->getData().getName().buffer(),
                       b->getWorldX(), b->getWorldY(), b->getWorldRotationX());
            }
            state.update(0.25f);
        }
    }
    delete sd;
    return 0;
}
