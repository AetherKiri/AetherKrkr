#include "PlayerInternal.h"

using namespace motion::internal;

namespace {

    tTJSNI_BaseLayer *resolveNativeLayer(iTJSDispatch2 *layerObject) {
        if(!layerObject) {
            return nullptr;
        }
        tTJSNI_BaseLayer *layer = nullptr;
        if(TJS_FAILED(layerObject->NativeInstanceSupport(
               TJS_NIS_GETINSTANCE, tTJSNC_Layer::ClassID,
               reinterpret_cast<iTJSNativeInstance **>(&layer))) || !layer) {
            return nullptr;
        }
        return layer;
    }

} // namespace

namespace motion {

    void SeparateLayerAdaptor::trackManagedTarget(const tTJSVariant &target) {
        if(target.Type() != tvtObject || !target.AsObjectNoAddRef()) {
            return;
        }
        const auto *ptr = target.AsObjectNoAddRef();
        for(const auto &existing : _managedTargets) {
            if(existing.Type() == tvtObject && existing.AsObjectNoAddRef() == ptr) {
                return;
            }
        }
        _managedTargets.push_back(target);
    }

    void SeparateLayerAdaptor::setPrivateRenderTarget(tTJSVariant v) {
        _privateRenderTarget = v;
        trackManagedTarget(v);
    }

    SeparateLayerAdaptor::~SeparateLayerAdaptor() {
        try {
            clear();
        } catch(...) {
            // The owner may already be shutting down during VM teardown.
        }
    }

    void SeparateLayerAdaptor::clear() {
        // A Layer is retained by its parent. Releasing the variant alone
        // leaves the last pose visible after the script invalidates the adaptor.
        std::vector<tTJSVariant> targets;
        targets.swap(_managedTargets);
        _privateRenderTarget.Clear();
        for(auto &target : targets) {
            auto *object = target.AsObjectNoAddRef();
            if(object && object != getOwner())
                object->Invalidate(0, nullptr, nullptr, object);
        }
    }

    tjs_error SeparateLayerAdaptor::assignCompat(tTJSVariant *result,
                                                 tjs_int numparams,
                                                 tTJSVariant **param,
                                                 iTJSDispatch2 *objthis) {
        if(result) {
            result->Clear();
        }

        using Adaptor = ncbInstanceAdaptor<SeparateLayerAdaptor>;
        auto *dest = Adaptor::GetNativeInstance(objthis, true);
        if(!dest)
            return TJS_E_INVALIDOBJECT;
        if(numparams < 1 || !param[0] || param[0]->Type() != tvtObject ||
           !param[0]->AsObjectNoAddRef())
            return TJS_E_INVALIDPARAM;
        auto *source = Adaptor::GetNativeInstance(param[0]->AsObjectNoAddRef());
        if(!source)
            return TJS_E_INVALIDPARAM;
        if(source == dest)
            return TJS_S_OK;
        auto *src = resolveNativeLayer(source->getPrivateRenderTargetObject());
        if(!src) {
            dest->clear();
            return TJS_S_OK;
        }
        // Copy the presentation to the other page's own child. The authored
        // base layer owns the background and must never receive these pixels.
        int width, height;
        auto *dst = resolveNativeLayer(
            dest->ensureRenderTarget(dest->getOwner(), width, height));
        if(!dst)
            return TJS_E_INVALIDOBJECT;
        dst->AssignImages(src);
        dst->SetSize(src->GetWidth(), src->GetHeight());
        dst->SetPosition(src->GetLeft(), src->GetTop());
        dst->SetType(src->GetType());
        dst->SetOpacity(src->GetOpacity());
        dst->SetVisible(src->GetVisible());
        return TJS_S_OK;
    }

} // namespace motion
