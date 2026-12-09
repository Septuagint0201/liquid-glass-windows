// Close is distinct from releasing a projected interface. Keep this owner a
// fully constructed member so partial capture construction also calls Close.
#pragma once
#include <exception>

namespace lg_live {
// How one resource is closed (and let go): its own Close. live_glass_pipeline.hpp gives Windows' capture session and
// frame pool a close with a time limit (capture_guard.hpp, 2026-12-03).
template<class Resource> struct CaptureCloser { static void close(Resource& value) { value.Close(); value=nullptr; } };
enum class CaptureOwnedResource { session, pool };
struct CaptureOwnerNullObserver {
    static void attempting(CaptureOwnedResource) noexcept {}
    static void succeeded(CaptureOwnedResource) noexcept {}
    static void failed(CaptureOwnedResource) noexcept {}
    static void destructing() noexcept {}
    static void destructor_failed() noexcept {}
};
template<class Pool,class Session,class Observer=CaptureOwnerNullObserver>
class CaptureSessionOwner final {
    template<class Resource>
    static void close_one(Resource& value,CaptureOwnedResource kind,std::exception_ptr& first_error) {
        if(!value) return;
        Observer::attempting(kind);
        try {CaptureCloser<Resource>::close(value); Observer::succeeded(kind);}
        catch(...) {if(!first_error) first_error=std::current_exception(); Observer::failed(kind);}
    }
public:
    Pool pool{nullptr};
    Session session{nullptr};
    CaptureSessionOwner()=default;
    CaptureSessionOwner(CaptureSessionOwner const&)=delete;
    CaptureSessionOwner& operator=(CaptureSessionOwner const&)=delete;
    void close() {
        std::exception_ptr first_error;
        close_one(session,CaptureOwnedResource::session,first_error);
        close_one(pool,CaptureOwnedResource::pool,first_error);
        // A successful Close is never repeated. A failed resource remains
        // owned for explicit retry; no HRESULT is silently normalized.
        if(first_error) std::rethrow_exception(first_error);
    }
    ~CaptureSessionOwner() noexcept {
        Observer::destructing();
        try {close();} catch(...) {Observer::destructor_failed();}
        // Remaining projected references release normally after a failure;
        // that is not evidence that their Close calls succeeded.
    }
};
}
