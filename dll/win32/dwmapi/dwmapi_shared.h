/*
 * PROJECT:     ReactOS DWM shared surfaces
 * LICENSE:     LGPL-2.1-or-later
 */
#pragma once

#include <windows.h>

BOOL DwmSharedCompositionIsEnabled(VOID);
HRESULT DwmSharedCompositionSet(UINT Action);
