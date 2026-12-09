#pragma once
#include <windows.h>
#include <oleauto.h>
#include <xamlom.h>

namespace lg_diagnostics {
// OnVisualTreeChange transfers these four BSTRs to the callback, including
// ignored nodes. Keep the guard alive until all synchronous reads finish;
// deferred work must capture values or COM objects, never these string pointers.
// Contract/provenance: docs/references.md, XAML callback string ownership.
class VisualElementStrings final {
public:
    explicit VisualElementStrings(VisualElement const& element) noexcept : element_(element) {}
    VisualElementStrings(VisualElementStrings const&)=delete;
    VisualElementStrings& operator=(VisualElementStrings const&)=delete;
    ~VisualElementStrings() noexcept {
        SysFreeString(element_.Type);
        SysFreeString(element_.Name);
        SysFreeString(element_.SrcInfo.FileName);
        SysFreeString(element_.SrcInfo.Hash);
    }
private:
    VisualElement element_;
};
}
