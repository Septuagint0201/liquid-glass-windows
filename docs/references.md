# References and License Boundaries

References are for research unless a future change records an exact adaptation.
No third-party source is vendored or copied in the current repository.

| Project | Role | Upstream license | Current usage |
| --- | --- | --- | --- |
| [liquidDX11](https://github.com/Pondot/liquidDX11) | First-generation Renderer reference: DXGI capture, Dual Kawase, D3D11/HLSL glass, spring motion | MIT; bundled dependencies retain their licenses | Conceptual/algorithm research only; no code copied |
| [DWMBlurGlass](https://github.com/Maplespe/DWMBlurGlass) | DWM integration, conventional blur fallback, symbols/update failure lessons | LGPL-3.0 | Architecture/compatibility reference only; no code copied |
| [Windhawk Mods](https://github.com/ramensoftware/windhawk-mods) at `8be5d442cd3d958f58b91428d3cf9039536924bd` | Taskbar XAML targets and lifecycle triggers; preview, Task View, and Alt+Tab symbol-name research in `windows-11-taskbar-styler.wh.cpp`, `dynamic-taskbar-transparency.wh.cpp`, `taskbar-thumbnails.wh.cpp`, and `alt-tab-per-monitor.wh.cpp` | Individual source headers identify GPL-3.0 | Conceptual/API and exact-name research only; no implementation code copied |
| [Windows 11 Start Menu Styler](https://github.com/ramensoftware/windhawk-mods/blob/main/mods/windows-11-start-menu-styler.wh.cpp) | Windhawk Start/Search host targeting | GPL-3.0 source header | Host-boundary reference only; no code copied |
| [Windhawk](https://github.com/ramensoftware/windhawk) at `d36d8fb119f897a687c31c343cf26f9f0dc8201e` | Mod runtime, settings, Hook and symbol tooling; `Wh_FindFirstSymbol` API contract | GPL-3.0 | External platform/API research; not vendored |
| [MinHook](https://github.com/TsudaKageyu/minhook) | Adapter-local hook fallback | BSD-2-Clause | Not included |
| [Direct3D 11](https://learn.microsoft.com/windows/win32/direct3d11/atoc-dx-graphics-direct3d-11) | Rendering API | Microsoft documentation terms | API documentation |
| [DXGI Desktop Duplication](https://learn.microsoft.com/windows/win32/direct3ddxgi/desktop-dup-api) | Explicit local backdrop-provider candidate | Microsoft documentation terms | API documentation |
| [DirectComposition](https://learn.microsoft.com/windows/win32/directcomp/directcomposition-portal) | Presentation/composition API | Microsoft documentation terms | API documentation |
| [Microsoft public symbols](https://learn.microsoft.com/windows-hardware/drivers/debugger/microsoft-public-symbols) | Official symbol source | Microsoft terms | Documentation/planned tooling |

Before copying, translating, or adapting implementation code, this file must
record the exact upstream repository and revision, affected upstream/local
files, copyright notice, license obligations, linkage/distribution analysis,
required notices/source handling, and reviewer decision. A conceptual reference
entry is not permission to copy.

The current all-rights-reserved license is not evidence that GPL/LGPL code can
be incorporated or distributed without additional obligations.

## 2026-09-28 standalone Composition experiment

`experiments/technical-validation/composition_probe.cpp` is original code using
public Windows APIs. Its `DesktopInterop` declaration supplies the documented
`ICompositorDesktopInterop` IID and method signatures missing from the installed
MinGW interop header. Exact local specification: Windows SDK 10.0.28000.0,
`Include/10.0.28000.0/winrt/windows.ui.composition.interop.h`,
`ABI::Windows::UI::Composition::Desktop::ICompositorDesktopInterop`.
The public surface bridge is documented at
[CreateCompositionSurfaceForSwapChain](https://learn.microsoft.com/en-us/windows/win32/api/windows.ui.composition.interop/nf-windows-ui-composition-interop-icompositorinterop-createcompositionsurfaceforswapchain).
This is an API declaration, not an adaptation of a reference-project
implementation; no SDK header or reference-project code is redistributed.
The experiment uses installed SDK/compiler interfaces under their existing
terms and introduces no GPL/LGPL implementation dependency. Public distribution
review remains separate.

## 2026-09-28 native Taskbar and backdrop follow-up

The new files in `mods/liquid-glass-taskbar/experiments/native-canary/` and
`experiments/technical-validation/host_backdrop_probe.cpp` are original
experiments. API contracts were checked against Microsoft documentation for
[InitializeXamlDiagnosticsEx](https://learn.microsoft.com/en-us/windows/win32/api/xamlom/nf-xamlom-initializexamldiagnosticsex),
[AdviseVisualTreeChange](https://learn.microsoft.com/en-us/windows/win32/api/xamlom/nf-xamlom-ivisualtreeservice-advisevisualtreechange),
[HostBackdropBrush](https://learn.microsoft.com/en-us/uwp/api/windows.ui.composition.compositor.createhostbackdropbrush),
and [CreateFromVisual](https://learn.microsoft.com/en-us/uwp/api/windows.graphics.capture.graphicscaptureitem.createfromvisual).
Installed `xamlom.h` and C++/WinRT headers supply the standard diagnostics APIs;
they are not vendored. The adapter uses no private offset or hook implementation.

The backdrop probe supplies the documented `IDirect3DDxgiInterfaceAccess` IID
and `GetInterface` ABI plus the `CreateDirect3D11DeviceFromDXGIDevice` function
declaration omitted by the installed MinGW headers. Exact specification:
Windows SDK 10.0.28000.0, `um/windows.graphics.directx.direct3d11.interop.h`.
Its DesktopInterop declaration has the same provenance recorded above. These
are API declarations, not SDK implementation code.

During troubleshooting, the already-listed Windhawk Mods revision
`8be5d442cd3d958f58b91428d3cf9039536924bd`,
`mods/windows-11-taskbar-styler.wh.cpp`, was consulted for API/interface names,
the `VisualDiagConnection` naming convention, worker-thread subscription
behavior, and the single-consumer caveat. No implementation was copied or
translated. The documented COM contracts are implemented independently; the
existing no-GPL/LGPL-implementation boundary remains unchanged. The exact
connection-name convention ultimately needs compatibility validation and is
not promoted into a cross-build support claim.

## 2026-09-29 backdrop-source investigation

Private DWM API names and ABI facts are researched from ADeltaX's original
[DWM thumbnail article](https://blog.adeltax.com/dwm-thumbnails-but-with-idcompositionvisual/)
and gist `c0e565a50d2cedb62dab5c13674cb8b5`, revision
`64c5526be30c6f821628d2a9dcc98217420d0430` (main.cpp raw blob
`fb2f72a9fa837459e475fc939598aea42c1023ca`). No license grant was found for the
gist; its implementation is **not copied, translated, or vendored**. Local
experiments are independently written. Only functional ABI facts (two function
names, argument types/order, and an update flag) are declared for interoperability.
No reference compositor bridge, window helper, ordinal resolver, or demo
implementation is adapted. This introduces no third-party implementation link;
it does not grant redistribution rights over that gist.

Before any call, the experiment must match the local dwmapi.dll SHA-256 and use
Microsoft's matching public PDB to resolve the exact names. An ordinal may be
cross-checked against a resolved name, never used as an unresolved fallback.
The initial symbol artifact is dwmapi.pdb GUID
`3C5ABB75-21E7-63C4-E7F7-7C274086191E`, age 1, obtained from Microsoft's symbol
server and verified with SDK SymChk. ABI/type compatibility is still a bounded
experiment, not a public Windows contract or a product support claim.

The independently written public thumbnail/WGC control uses Microsoft's
[DwmRegisterThumbnail](https://learn.microsoft.com/en-us/windows/win32/api/dwmapi/nf-dwmapi-dwmregisterthumbnail)
and [CreateForWindow](https://learn.microsoft.com/en-us/windows/win32/api/windows.graphics.capture.interop/nf-windows-graphics-capture-interop-igraphicscaptureiteminterop-createforwindow)
contracts through installed headers. Its DxgiAccess declaration has the same
Windows SDK 10.0.28000.0 provenance recorded for the preceding backdrop probe;
no third-party sample or SDK implementation is copied.

The multi-window follow-up is also original. Its public metadata/thumbnail
contracts are [DWM_THUMBNAIL_PROPERTIES](https://learn.microsoft.com/en-us/windows/win32/api/dwmapi/ns-dwmapi-dwm_thumbnail_properties)
and [GetLayeredWindowAttributes](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getlayeredwindowattributes).
The fixture covers uniform alpha set with SetLayeredWindowAttributes, not
UpdateLayeredWindow/per-pixel alpha. The capture declarations retain the SDK
provenance above. `captured_glass.hpp` invokes this repository's existing device,
surface-field, blur, material, and composite implementations; it does not copy
an external rendering implementation or change their license dependencies.

The original receiver-visibility follow-up uses the public
[DWMWA_CLOAK / DWMWA_CLOAKED contract](https://learn.microsoft.com/en-us/windows/win32/api/dwmapi/ne-dwmapi-dwmwindowattribute)
and Win32 [window ownership/visibility](https://learn.microsoft.com/en-us/windows/win32/winmsg/window-features)
APIs through installed headers. WGC freshness, initialization eligibility,
screen pixels, and hit testing are measured locally; no third-party example
implementation or private symbol code was copied into this follow-up.

The original local real-desktop probe adds public
[DwmQueryThumbnailSourceSize](https://learn.microsoft.com/en-us/windows/win32/api/dwmapi/nf-dwmapi-dwmquerythumbnailsourcesize),
[DWM thumbnail properties](https://learn.microsoft.com/en-us/windows/win32/api/dwmapi/ns-dwmapi-dwm_thumbnail_properties),
window enumeration/placement, screen BitBlt, and the documented
`DWMWA_WINDOW_CORNER_PREFERENCE` receiver attribute. The same installed
Windows SDK declarations and WGC interoperability provenance apply. Microsoft
API documentation was consulted; no documentation sample or external project
implementation was copied. Coordinate behavior, source destruction, opacity,
and pixel matching are independently measured; they are not inferred support
guarantees from the API documentation. This introduces no new third-party
implementation or license dependency.

The subsequent `window_gpu_compositor.hpp` and `window_composite.hlsl` are
original experiment code using the same public WGC contracts, existing Win32
window geometry/alpha APIs, and standard D3D11 premultiplied source-over
blending. The integer-pixel shader is independently written and compiled with
the installed SDK; no reference project or sample implementation is adapted.
The capture-indicator constraints were checked against Microsoft's
[GraphicsCaptureSession.IsBorderRequired](https://learn.microsoft.com/en-us/uwp/api/windows.graphics.capture.graphicscapturesession.isborderrequired)
documentation. This experiment does not invoke the documented consent flow,
declare a package capability, or bypass the indicator. All capture/alpha and
nonclient behavior claims are bounded local measurements in the follow-up report.

The source-contract isolation follow-up uses the documented
[DWMNCRENDERINGPOLICY](https://learn.microsoft.com/en-us/windows/win32/api/dwmapi/ne-dwmapi-dwmncrenderingpolicy)
and [DWMWA_NCRENDERING_ENABLED](https://learn.microsoft.com/en-us/windows/win32/api/dwmapi/ne-dwmapi-dwmwindowattribute)
contracts from the installed SDK. The original diagnostic disables nonclient
rendering only for its fresh application fixture and queries it in every
scene; it is not a compatibility workaround for user windows. The metadata
audit and regional pixel comparisons are independently written; no external
implementation or new license dependency is introduced.

The shared-composition follow-up consults the same ADeltaX article/gist revision
already recorded above for the destination's live-preview exclusion requirement
and the functional `DwmpCreateSharedThumbnailVisual` ABI (destination/source
HWNDs, flags, DWM thumbnail properties, device, visual output, and thumbnail
output; creation flag 2). No helper, window setup, compositor bridge, resolver,
or implementation from that unlicensed reference is copied or translated.
The exact allowlisted local DLL was inspected read-only to cross-check argument
marshalling, not patched or redistributed. Its matching Microsoft public PDB
resolves the additional exact name at RVA 0x1f30; ordinal 147 is only a
post-resolution cross-check, never a fallback.

The independently written receiver uses public
[DWMWA_EXCLUDED_FROM_PEEK](https://learn.microsoft.com/en-us/windows/win32/api/dwmapi/ne-dwmapi-dwmwindowattribute)
on its own HWND. Private update acceptance with this attribute is a local
measurement, not a documented guarantee of equivalence to all private
live-preview attributes. Layer order follows Microsoft's
[IDCompositionVisual::AddVisual](https://learn.microsoft.com/en-us/windows/win32/api/dcomp/nf-dcomp-idcompositionvisual-addvisual)
contract: with a non-null wallpaper sibling, TRUE inserts the shared window
visual in front of it. The null-sibling case has different ordering semantics.

The capture lifetime correction follows Microsoft's
[Screen capture: Process capture frames](https://learn.microsoft.com/en-us/windows/apps/develop/media-authoring-processing/screen-capture#process-capture-frames)
contract (consulted 2026-09-29): returning a frame to its pool also ends safe
use of its underlying surface. The original receiver reader now copies to
an owned GPU texture before closing the frame, and uses that snapshot for
both CPU validation and later HLSL. No documentation sample or third-party
implementation was copied; this adds no license dependency.

The original Taskbar eligibility/control helper consults Microsoft's
[DwmRegisterThumbnail](https://learn.microsoft.com/en-us/windows/win32/api/dwmapi/nf-dwmapi-dwmregisterthumbnail)
top-level source/destination requirement and
[IGraphicsCaptureItemInterop::CreateForWindow](https://learn.microsoft.com/en-us/windows/win32/api/windows.graphics.capture.interop/nf-windows-graphics-capture-interop-igraphicscaptureiteminterop-createforwindow)
contract (2026-09-29). API success and pixel fidelity are measured separately.
No sample or reference implementation was copied, and no new license dependency
was introduced. Private shared-source ABI and exact-image provenance remain as
recorded above; no new flag, symbol, or guessed offset is used.

The owned composition matrix uses the documented
[CreateSwapChainForComposition](https://learn.microsoft.com/en-us/windows/win32/api/dxgi1_2/nf-dxgi1_2-idxgifactory2-createswapchainforcomposition)
and [DCompositionCreateDevice2](https://learn.microsoft.com/en-us/windows/win32/api/dcomp/nf-dcomp-dcompositioncreatedevice2)
contracts (consulted 2026-09-30). A null factory rendering-device argument is
documented; the helper supplies swapchain content rather than asking that
factory to allocate a DirectComposition drawing surface. Source upload,
selection matrix and debug reporting are original code. No documentation
sample, external implementation or new license dependency is incorporated.

The independent screen witness uses Microsoft's
[CreateForMonitor](https://learn.microsoft.com/en-us/windows/win32/api/windows.graphics.capture.interop/nf-windows-graphics-capture-interop-igraphicscaptureiteminterop-createformonitor)
contract (consulted 2026-09-30). Its original reader crops only the diagnostic
ROI, rejects old timestamps and copies pixels while the frame lease is live.
It is an in-memory validation oracle, never a provider input or saved screenshot.

The original child-hosting matrix follows Microsoft's
[IDCompositionDevice::CreateTargetForHwnd](https://learn.microsoft.com/en-us/windows/win32/api/dcomp/nf-dcomp-idcompositiondevice-createtargetforhwnd)
contract (consulted 2026-09-30). A target may bind to an owned child HWND; the
method's topmost argument orders its visual against that HWND's children and
is distinct from the root's WS_EX_TOPMOST band. No sample implementation is
copied. The test independently verifies Win32 parent/root and pixel geometry;
it makes no XAML-island or shell-bridge equivalence claim.

The original Windows.UI.Composition desktop-target helper uses the public
[Win32 visual-layer interop](https://learn.microsoft.com/en-us/windows/uwp/composition/using-the-visual-layer-with-win32),
[swapchain-surface interop](https://learn.microsoft.com/en-us/windows/win32/api/windows.ui.composition.interop/nf-windows-ui-composition-interop-icompositorinterop-createcompositionsurfaceforswapchain),
[dispatcher queue lifecycle](https://learn.microsoft.com/en-us/windows/win32/api/dispatcherqueue/nf-dispatcherqueue-createdispatcherqueuecontroller)
and [RequestCommitAsync](https://learn.microsoft.com/en-us/uwp/api/windows.ui.composition.compositor.requestcommitasync?view=winrt-26100)
contracts (consulted 2026-09-30). Its dispatcher, surface-brush/sprite wiring,
bounded commit/shutdown waits and cleanup are independently written; no example
or reference-project implementation is copied or translated.

The compiler's MinGW interop header lacks ICompositorDesktopInterop. The local
narrow declaration records only the functional public COM ABI (IID
29E691FA-4567-4DCA-B319-D0F207EB6807, IUnknown inheritance, CreateDesktopWindowTarget
and EnsureOnThread in SDK order). It was checked against Microsoft Windows SDK
10.0.28000.0 `winrt/windows.ui.composition.interop.h`, lines 172-183, SHA-256
`0D14895DDD6897B95D5A7FF4D4515460D60FB21A52226105B26C2DD247ED8720`.
The SDK remains Microsoft-copyrighted; its header is neither vendored nor
redistributed. Only interoperability signatures/GUID values are expressed in
original declarations; this incorporates no SDK implementation or additional
licensed code dependency. No private symbol, offset or flag is added.

The original owned Windows.UI.Xaml helper follows Microsoft's
[XAML hosting lifecycle](https://learn.microsoft.com/en-us/windows/uwp/xaml-islands/using-the-xaml-hosting-api),
[AttachToWindow](https://learn.microsoft.com/en-us/windows/win32/api/windows.ui.xaml.hosting.desktopwindowxamlsource/nf-windows-ui-xaml-hosting-desktopwindowxamlsource-idesktopwindowxamlsourcenative-attachtowindow),
[message translation](https://learn.microsoft.com/en-us/windows/uwp/xaml-islands/advanced-scenarios-xaml-islands-cpp),
and [application manifest](https://learn.microsoft.com/en-us/windows/win32/sbscs/application-manifests)
contracts (consulted 2026-09-30). It uses installed C++/WinRT and public XAML
interop headers; no sample or reference-project implementation is copied.

The old MinGW winnt.h lacks the MaxVersionTested compatibility element member.
The helper expresses only the functional public layout GUID, DWORD type and
ULONGLONG MaxVersionTested, with the documented maximum-version type value 3.
This was checked against Microsoft Windows SDK 10.0.28000.0 `um/winnt.h`,
lines 25314-25340, SHA-256
`FB3D10C0DCC86C737C91652182B81F6BFF33A189803570B8DCAA818C96C5B99A`.
QueryActCtxW is resolved by its public export name because the bundled import
library does not link that entry. The SDK header remains Microsoft-copyrighted
and is not vendored; this original interoperability declaration includes no
SDK implementation or additional licensed code dependency. No private offset,
signature, symbol or hook is added.

The original cooperating-process fixture uses Microsoft's public
[CreateProcess](https://learn.microsoft.com/en-us/windows/win32/procthread/creating-processes),
[inherited-handle allowlist](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-updateprocthreadattribute),
[job lifetime](https://learn.microsoft.com/en-us/windows/win32/api/winnt/ns-winnt-jobobject_basic_limit_information)
and [foreground request](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setforegroundwindow)
contracts (consulted 2026-09-30). Its mapping/event protocol, process guards,
diagnostic sampling and tests are original code using installed SDK declarations;
no documentation sample or reference-project implementation is copied. The
worker is a new instance of the owned executable, not an injected component.

The monitor exclusion controls and native affinity lease are original code using
Microsoft's public [monitor capture factory](https://learn.microsoft.com/en-us/windows/win32/api/windows.graphics.capture.interop/nf-windows-graphics-capture-interop-igraphicscaptureiteminterop-createformonitor)
and [SetWindowDisplayAffinity](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setwindowdisplayaffinity)
contracts (consulted 2026-09-30). No reference implementation or documentation
sample is copied. The latter changes a current-process top-level window's
capture policy; it cannot select an individual XAML visual. The native experiment
uses the separately documented diagnostics entry point and the existing exact
module/tree gates; it adds no private symbol, offset or hook.

The original live pipeline uses the same public capture factory with
[CreateFreeThreaded](https://learn.microsoft.com/en-us/uwp/api/windows.graphics.capture.direct3d11captureframepool.createfreethreaded?view=winrt-26100),
[QPC frame timestamps](https://learn.microsoft.com/en-us/uwp/api/windows.graphics.capture.direct3d11captureframe.systemrelativetime?view=winrt-28000),
and [GPU region copies](https://learn.microsoft.com/en-us/windows/win32/api/d3d11/nf-d3d11-id3d11devicecontext-copysubresourceregion)
(consulted 2026-09-30). It uses installed SDK ABI declarations and existing
project shaders/surface model. No documentation sample or reference project
implementation is copied, and no new external code license is introduced.

The original background replacement lease uses public
[GetElementVisual](https://learn.microsoft.com/en-us/uwp/api/windows.ui.xaml.hosting.elementcompositionpreview.getelementvisual?view=winrt-28000)
and [Visual.IsVisible](https://learn.microsoft.com/en-us/uwp/api/windows.ui.composition.visual.isvisible?view=winrt-26100)
(consulted 2026-09-30). The latter controls visibility of that Composition subtree.
No reference implementation or sample is copied. Exact Taskbar node selection
remains experiment-only under mods/; Core and production shaders are unchanged.

The original owned diagnostic arbitration fixture uses the documented
[InitializeXamlDiagnosticsEx](https://learn.microsoft.com/en-us/windows/win32/api/xamlom/nf-xamlom-initializexamldiagnosticsex),
[AdviseVisualTreeChange](https://learn.microsoft.com/en-us/windows/win32/api/xamlom/nf-xamlom-ivisualtreeservice-advisevisualtreechange)
and [UnadviseVisualTreeChange](https://learn.microsoft.com/en-us/windows/win32/api/xamlom/nf-xamlom-ivisualtreeservice-unadvisevisualtreechange)
(consulted 2026-09-30). COM factory scaffolding follows this project's existing
original experiment. No third-party implementation or documentation sample was
copied. Multi-client behavior is measured, not inferred from API return codes.

The single-owner session controller, callback queue, owned two-surface fixture
and standalone digest diagnostic are original project code. They reuse the
already documented public XAML/capture/Composition contracts and existing
project GPU pipeline; no reference-project or documentation sample code is
copied, and no external implementation license is added.

The runtime command protocol, admission checks, surface transaction and owner
watchdog are original project code using installed Windows SDK/C++/WinRT
declarations. Existing project rendering and visibility code is shared through
forwarding experiment headers, not copied from a reference project. No new
third-party source implementation or license dependency is introduced.

The capture lifetime controls and session-scoped device ownership are original
project code. Consulted public contracts on 2026-10-02:
[frame-pool Create](https://learn.microsoft.com/en-us/uwp/api/windows.graphics.capture.direct3d11captureframepool.create),
[CreateFreeThreaded](https://learn.microsoft.com/en-us/uwp/api/windows.graphics.capture.direct3d11captureframepool.createfreethreaded),
[ClearState](https://learn.microsoft.com/en-us/windows/win32/api/d3d11/nf-d3d11-id3d11devicecontext-clearstate)
and [Flush](https://learn.microsoft.com/en-us/windows/win32/api/d3d11/nf-d3d11-id3d11devicecontext-flush).
Flush submits work and deferred destruction; it is not a GPU-completion wait.
No documentation sample or third-party implementation was copied. Resource
growth and the effect of device reuse are measured locally, not attributed to
a particular Windows/driver defect by these API references.

The 2026-10-03 owned memory controls use original project code and installed
SDK declarations. The optional post-run heap-cache experiment follows
[HeapSetInformation / HeapOptimizeResources](https://learn.microsoft.com/en-us/windows/win32/api/heapapi/nf-heapapi-heapsetinformation)
and [HEAP_OPTIMIZE_RESOURCES_INFORMATION](https://learn.microsoft.com/en-us/windows/win32/api/winnt/ns-winnt-heap_optimize_resources_information).
It only requests unused-cache decommit inside the owned probe. This is a
diagnostic distinction, not a production memory fix. No sample implementation
was copied and no third-party implementation license is introduced.

The owned UMDH runner is original orchestration based on Microsoft's
[UMDH workflow](https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/using-umdh-to-find-a-user-mode-memory-leak)
and [preparation requirements](https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/preparing-to-use-umdh),
consulted 2026-10-03. Only the dedicated test image receives UST; symbol path
and OANOCACHE are process-local. No source implementation was copied.
Microsoft also documents a [Windows 11 UMDH stack-collection issue](https://learn.microsoft.com/en-us/troubleshoot/windows/win32/umdh-windows-11-sdk-not-work-fine).
Installed tool version is recorded before use; missing-stack warnings must fail
the capture rather than silently qualify memory or prompt larger trace buffers.

### XAML callback string ownership (2026-10-03)

The original `mods/liquid-glass-taskbar/visual_element_strings.hpp` scope guard
follows the ownership contract explicitly recorded in Microsoft's MIT-licensed
[LiveVisualTree.cpp at 7b68d3e0b771a57d80098799406234efee479517](https://github.com/microsoft/microsoft-ui-xaml/blob/7b68d3e0b771a57d80098799406234efee479517/dxaml/xcp/components/xamlDiagnostics/LiveVisualTree.cpp#L153-L160).
`AddElementToLVT` and `GiveRootToCallback` transfer the strings to the callback;
`PopulateElementInfo` and `GetSourceInfo` populate Type, Name, FileName and Hash.
This explains the ownership that the SDK's by-value `[in]` parameter alone does
not clarify. The implementation uses installed SDK types and SysFreeString;
no reference implementation is copied and no external dependency is added.
MIT is compatible with this project's use. No private diagnostics interface,
offset or hook is introduced by this fix.

The original read-only `runtime/inspect-displays.ps1` uses public
[EnumDisplayMonitors](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-enumdisplaymonitors),
[SetThreadDpiAwarenessContext](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setthreaddpiawarenesscontext)
and [ABM_GETSTATE](https://learn.microsoft.com/en-us/windows/win32/shell/abm-getstate)
contracts (consulted 2026-10-03), plus installed Win32 ABI declarations.
It restores only its calling thread's temporary DPI context and never changes
display configuration. No sample implementation is copied. Taskbar-window DPI
is reported as such; the inventory is not HDR/GPU/refresh-rate qualification.

### Public XAML source-to-host identity (2026-10-03)

The original `mods/liquid-glass-taskbar/xaml_host_identity.hpp` combines the
documented [DesktopWindowXamlSource.Content](https://learn.microsoft.com/en-us/uwp/api/windows.ui.xaml.hosting.desktopwindowxamlsource.content)
and [UIElement.XamlRoot](https://learn.microsoft.com/en-us/uwp/api/windows.ui.xaml.uielement.xamlroot)
object relationships with [IDesktopWindowXamlSourceNative::get_WindowHandle](https://learn.microsoft.com/en-us/windows/win32/api/windows.ui.xaml.hosting.desktopwindowxamlsource/nf-windows-ui-xaml-hosting-desktopwindowxamlsource-idesktopwindowxamlsourcenative-get_windowhandle).
COM identity selects the source; public HWND ancestry and process/thread checks
validate its containing window. Size, DPI, thread coincidence and enumeration
order are never used to choose between roots. Only API contracts and installed
SDK declarations are used; no reference implementation was copied. The helper
is currently exercised by owned controls and metadata diagnostics, not admitted
as a native multi-display renderer.

### Device-loss validation preparation (2026-10-03)

The original owned `runtime_device_loss_probe.hpp` follows the public
[GetDeviceRemovedReason](https://learn.microsoft.com/en-us/windows/win32/api/d3d11/nf-d3d11-id3d11device-getdeviceremovedreason)
contract to observe actual removal and distinguish healthy replacement devices.
Microsoft's [device-removed testing guidance](https://learn.microsoft.com/en-us/windows/uwp/gaming/handling-device-lost-scenarios#testing-device-removed-handling)
documents `DXCap -forcetdr`; the installed Microsoft-signed tool's read-only help
confirms the option. Only API contracts and command semantics are used; no sample
code is copied. The observer cannot trigger a reset, and any adapter-wide trigger
requires separate explicit approval. A passing no-reset smoke is not removal
or hardware recovery evidence.

### High-refresh XAML scheduling experiment (2026-10-04)

The original experimental RuntimeTap handler uses the public
[Windows.UI.Xaml.Media.CompositionTarget.Rendering event](https://learn.microsoft.com/en-us/uwp/api/windows.ui.xaml.media.compositiontarget.rendering)
to receive XAML rendering callbacks for DirectX interop. A separate timer retains
discovery/lifecycle progress; both callbacks are revoked before UI cleanup is
acknowledged. Only the API contract and installed C++/WinRT declarations are
used; no external implementation or sample code was copied. Callback availability
does not establish achieved refresh rate, physical scanout or native compatibility.

### Owned compositor motion stimulus (2026-10-04)

The original `owned_motion_source.hpp` uses the public
[Windows.UI.Composition.ScalarKeyFrameAnimation](https://learn.microsoft.com/en-us/uwp/api/windows.ui.composition.scalarkeyframeanimation)
contract: scalar keyframes, linear easing, duration, iteration and `StartAnimation`
on a sprite offset. It reuses the project's existing desktop-target/commit
interop. Only API contracts and installed declarations were used; no external
implementation or sample code was copied. Pixel witnesses confirm actual
captured motion, not a guaranteed compositor, capture or physical refresh rate.
The optional original fixture loop follows the documented
[MsgWaitForMultipleObjectsEx](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-msgwaitformultipleobjectsex)
zero-handle and `MWMO_INPUTAVAILABLE` contracts. It waits for queued input or
the remaining bounded deadline; it does not request a new system timer resolution.

### Owned memory and D3D object diagnostics (2026-10-04)

The original offscreen graph control uses the public
[D3D11_QUERY_EVENT](https://learn.microsoft.com/en-us/windows/win32/api/d3d11/ne-d3d11-d3d11_query),
[GetData](https://learn.microsoft.com/en-us/windows/win32/api/d3d11/nf-d3d11-id3d11devicecontext-getdata)
and [Flush](https://learn.microsoft.com/en-us/windows/win32/api/d3d11/nf-d3d11-id3d11devicecontext-flush)
contracts. An explicitly flushed event witnesses completion of earlier context
commands; Flush alone is asynchronous, and neither operation proves eviction of
all driver caches.

The separate owned object audit follows
[ReportLiveDeviceObjects](https://learn.microsoft.com/en-us/windows/win32/api/d3d11sdklayers/nf-d3d11sdklayers-id3d11debug-reportlivedeviceobjects)
and the public
[D3D11_RLDO_FLAGS](https://learn.microsoft.com/en-us/windows/win32/api/d3d11sdklayers/ne-d3d11sdklayers-d3d11_rldo_flags)
contract. IGNORE_INTERNAL excludes objects with zero external reference counts;
its documented value 0x4 is missing from the bundled MinGW enum. A small C11
bridge uses the SDK's C interface for the documented combined flag value 6.
The C++ caller passes UINT, avoiding construction of an out-of-range value of
the old non-fixed C++ enum. No SDK file or interface layout is modified.
Positive and negative texture controls verify that reports are actually observed.
This is an API-visible object audit, not a driver-heap or process-memory census.
Only documented API contracts and installed declarations are used; no sample or
external implementation code is copied and no new dependency is introduced.

### Owned handle census (2026-10-04)

The original `owned_handle_probe.hpp` uses the public Windows
[Process Snapshotting capture flags](https://learn.microsoft.com/en-us/windows/win32/api/processsnapshot/ne-processsnapshot-pss_capture_flags)
for handles and supported type-specific information only. It does not request
names, stacks or a VA clone. Classification respects the validity flags in
[PSS_HANDLE_ENTRY](https://learn.microsoft.com/en-us/windows/win32/api/processsnapshot/ns-processsnapshot-pss_handle_entry)
and preserves unknown/unsupported types. The queried
[handle count](https://learn.microsoft.com/en-us/windows/win32/api/processsnapshot/ns-processsnapshot-pss_handle_information)
must match a full
[PssWalkSnapshot](https://learn.microsoft.com/en-us/windows/win32/api/processsnapshot/nf-processsnapshot-psswalksnapshot)
walk ending with ERROR_NO_MORE_ITEMS. Walk-marker and
[snapshot release](https://learn.microsoft.com/en-us/windows/win32/api/processsnapshot/nf-processsnapshot-pssfreesnapshot)
are explicitly checked before reporting success.

Only documented API contracts and installed SDK declarations are used; no
external implementation or sample code is copied. Known unnamed objects and a
duplicate event handle provide positive/negative controls. PSS can allocate
diagnostic storage itself, so this separate route records observer counters
and does not convert private-byte readings into memory acceptance. Supported
object types do not identify their allocation owner or prove a leak.

The optional type-name route additionally requests PSS name information, using
the documented byte length, lifetime and validity of TypeName. Object-name
metadata may therefore be captured by Windows, but ObjectName is never read or
logged. The original code aggregates only bounded, hex-encoded ASCII type labels
and explicit missing/invalid counts; it copies no external implementation.

The source-only follow-up reuses this original census, the project's existing
`MonitorSource`, and the documented D3D EVENT/InfoQueue coverage helpers from the
owned object audit. It compares public capture operations in fresh owned
processes, without private object layouts, endpoint queries or system changes.
GPU completion is not treated as WGC/RPC drainage. No external implementation
code or new dependency is introduced.

### Capture lifetime and memory release boundaries (2026-10-05)

The matched-counter and apartment diagnostics use the public
[GetProcessMemoryInfo](https://learn.microsoft.com/en-us/windows/win32/api/psapi/nf-psapi-getprocessmemoryinfo),
[GetProcessHandleCount](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-getprocesshandlecount),
[CoGetApartmentType](https://learn.microsoft.com/en-us/windows/win32/api/combaseapi/nf-combaseapi-cogetapartmenttype)
and [CoUninitialize](https://learn.microsoft.com/en-us/windows/win32/api/combaseapi/nf-combaseapi-couninitialize)
contracts. Current-thread COM/RPC teardown does not prove all-process background
drainage; no native host's apartment is uninitialized by these controls.

The original capture resource owner applies C++
[constructor exception safety](https://learn.microsoft.com/en-us/cpp/cpp/how-to-design-for-exception-safety)
to the documented
[GraphicsCaptureSession.Close](https://learn.microsoft.com/en-us/uwp/api/windows.graphics.capture.graphicscapturesession.close)
and [Direct3D11CaptureFramePool.Close](https://learn.microsoft.com/en-us/uwp/api/windows.graphics.capture.direct3d11captureframepool.close)
operations. A fully constructed member supplies cleanup when the outer
constructor does not finish. Each resource close is attempted independently;
the first failure is preserved and a failed resource remains available to retry.
The dedicated owned fault build exercises the actual project constructor; no
hook into a foreign process or private Windows layout is used. No external
implementation or sample source was copied.

The [screen-capture frame lifetime contract](https://learn.microsoft.com/en-us/windows/apps/develop/media-authoring-processing/screen-capture)
also describes return of captured frames to their pool according to object
lifetime. Skipping an explicit Close during an exception is therefore not by
itself evidence of a leaked frame. This observation is retained separately from
the explicit constructor/session shutdown repair and measured memory results.

### Late heap checkpoints (2026-10-05)

The dedicated owned-process checkpoint producer, elevated caller and offline
allocation parser are original project code. Microsoft's
[UMDH preparation](https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/preparing-to-use-umdh)
and [comparison workflow](https://learn.microsoft.com/en-us/windows-hardware/drivers/debugger/using-umdh-to-find-a-user-mode-memory-leak)
define the image UST flag, process-local OANOCACHE setting and snapshot comparison.
Only allocations with collected stacks appear in these dumps; their sum is not
the process's private commit. Profiling itself changes the workload.

The checkpoint transaction uses the public
[FILE_RENAME_INFO](https://learn.microsoft.com/en-us/windows/win32/api/winbase/ns-winbase-file_rename_info)
and [SetFileInformationByHandle](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-setfileinformationbyhandle)
contracts to consume the same opened, validated file without overwriting another
accepted marker. No private structure, guessed offset or external implementation
was copied. These references supply API contracts only.

The optional external address observer uses public
[VirtualQueryEx](https://learn.microsoft.com/en-us/windows/win32/api/memoryapi/nf-memoryapi-virtualqueryex)
and [MEMORY_BASIC_INFORMATION](https://learn.microsoft.com/en-us/windows/win32/api/winnt/ns-winnt-memory_basic_information)
contracts with query/synchronize access only. The explicit x64 SDK layout is
checked before use. Free-region undefined fields are omitted, reserved-region
protection is null, and copy-on-write pages retain their reported image/mapped
classification. A complete sequential walk is not an atomic process snapshot;
the same allocation-base address across time does not prove object identity.

### Owned WinRT wrapper lifetime control (2026-10-05)

The original diagnostic control follows the public
[IDirect3DDevice](https://learn.microsoft.com/en-us/uwp/api/windows.graphics.directx.direct3d11.idirect3ddevice?view=winrt-26100),
[CreateDirect3D11DeviceFromDXGIDevice](https://learn.microsoft.com/en-us/windows/win32/api/windows.graphics.directx.direct3d11.interop/nf-windows-graphics-directx-direct3d11-interop-createdirect3d11devicefromdxgidevice)
and [IClosable.Close](https://learn.microsoft.com/en-us/uwp/api/windows.foundation.iclosable.close?view=winrt-26100)
contracts. Close is available, but shared-native-device behavior requires an
actual compatibility check. Successful Close does not witness all asynchronous
WGC or RPC work finishing. Retaining a native COM reference does not by itself
guarantee that Close cannot affect another consumer. No external implementation
was copied. The matched comparison did not establish a memory benefit, so no
corresponding production lifetime change was made.

### Owned capture apartment control (2026-10-05)

The original standalone three-arm control uses the documented
[CreateFreeThreaded](https://learn.microsoft.com/en-us/uwp/api/windows.graphics.capture.direct3d11captureframepool.createfreethreaded),
[STA message-processing](https://learn.microsoft.com/en-us/windows/win32/com/single-threaded-apartments)
and [D3D11 threading](https://learn.microsoft.com/en-us/windows/win32/direct3d11/overviews-direct3d-11-render-multi-thread-intro)
contracts. WinRT capture objects remain on their source thread; native device
context work is serialized while the owning UI continues processing messages.
GPU EVENT completion is not evidence of all WGC/RPC activity ending.

[APTTYPEQUALIFIER](https://learn.microsoft.com/en-us/windows/win32/api/objidlbase/ne-objidlbase-apttypequalifier)
defines the implicit MTA state observed after the control's single matched
CoUninitialize call. The diagnostic accepts either CO_E_NOTINITIALIZED or the
precise S_OK/MTA/IMPLICIT_MTA combination as retirement of its owned STA. It does
not repeat uninit calls to force another result and rejects explicit MTA, STA,
neutral or unknown states. The earlier stricter diagnostic failures remain
recorded. The own-window stimulus uses
[SetWindowPos](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setwindowpos)
to show without activation despite the hidden console launch; the first
[ShowWindow](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-showwindow)
can use the caller's STARTUPINFO instead of its argument. Point ownership and
pixel checks are not claimed to be an atomic visibility guarantee. These sources
provide API contracts only; no external implementation was copied.

The owned capture-item request comparison also uses the public
[screen-capture contract](https://learn.microsoft.com/en-us/windows/apps/develop/media-authoring-processing/screen-capture),
which permits multiple capture sessions associated with one capture item, and
[IGraphicsCaptureItemInterop.CreateForMonitor](https://learn.microsoft.com/en-us/windows/win32/api/windows.graphics.capture.interop/nf-windows-graphics-capture-interop-igraphicscaptureiteminterop-createformonitor).
The diagnostic compares repeated public requests against retaining one provider
reference while recreating pools/sessions. API request counts and releasing a
local reference do not prove unique system-object creation or destruction.
The small guarded provider and probe are original project code; no external
implementation was copied.

The owned device-debug control uses
[ID3D11Device.GetCreationFlags](https://learn.microsoft.com/en-us/windows/win32/api/d3d11/nf-d3d11-id3d11device-getcreationflags)
and the actual InfoQueue QueryInterface result to distinguish debug-device
observability in the same executable. Native GPU completion and owned-pixel
witnesses remain active when InfoQueue is absent. The control records that
absence as NOT_OBSERVED and makes no allocator-owner claim from debug-layer or
observer-path differences. No external implementation was copied.
