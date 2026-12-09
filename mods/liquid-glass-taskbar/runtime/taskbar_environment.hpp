// Read-only native shell policy shared by admission and active surfaces.
#pragma once
#include <windows.h>
#include <shellapi.h>
namespace lg_runtime {
inline bool fixed_taskbar_mode() {
    APPBARDATA data{}; data.cbSize=sizeof(data);
    return (SHAppBarMessage(ABM_GETSTATE,&data)&ABS_AUTOHIDE)==0;
}
}
