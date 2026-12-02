// Stand-in for native/cocos/editor-support/MiddlewareManager.h when compiling DragonBones for
// the fuzz harnesses: the real header pulls in the script-engine bindings (V8), but
// dragonbones/armature/IArmatureProxy.h only needs the header to exist (it uses nothing from
// it). Declares the same IMiddleware interface so any use stays type-compatible.
#pragma once
namespace cc {
namespace middleware {
class IMiddleware {
public:
    IMiddleware() = default;
    virtual ~IMiddleware() = default;
    virtual void update(float dt) = 0;
    virtual void render(float dt) = 0;
};
}  // namespace middleware
}  // namespace cc
