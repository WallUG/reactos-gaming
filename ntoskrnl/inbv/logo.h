/*
 * PROJECT:     ReactOS Kernel
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     Boot Theme & Animation header
 * COPYRIGHT:   Copyright 2020 Dmitry Borisov (di.sean@protonmail.com)
 */

#pragma once

//
// Positions of areas and images
//

#define VID_SCROLL_AREA_LEFT       32
#define VID_SCROLL_AREA_TOP        80
#define VID_SCROLL_AREA_RIGHT     631
#define VID_SCROLL_AREA_BOTTOM    400

#define VID_PROGRESS_BAR_LEFT     259
#define VID_PROGRESS_BAR_TOP      352
#define VID_PROGRESS_BAR_WIDTH    121
#define VID_PROGRESS_BAR_HEIGHT   12

/* 16px space between shutdown logo and message */
#define VID_SHUTDOWN_LOGO_LEFT    225
#define VID_SHUTDOWN_LOGO_TOP     114
#define VID_SHUTDOWN_MSG_LEFT     213
#define VID_SHUTDOWN_MSG_TOP      354

#define VID_SKU_AREA_LEFT         418
#define VID_SKU_AREA_TOP          230
#define VID_SKU_AREA_RIGHT        454
#define VID_SKU_AREA_BOTTOM       256

#define VID_SKU_SAVE_AREA_LEFT    413
#define VID_SKU_SAVE_AREA_TOP     237

#define VID_SKU_TEXT_LEFT         180
#define VID_SKU_TEXT_TOP          121

#define VID_FOOTER_BG_TOP        (SCREEN_HEIGHT - 59)

#define VID_GAMING_HEADER_HEIGHT   80
#define VID_GAMING_FOOTER_HEIGHT   59
#define VID_GAMING_BACKGROUND      BV_COLOR_DARK_GRAY

#define VID_GAMING_FAN_SLOT_0       9
#define VID_GAMING_FAN_SLOT_1      11
#define VID_GAMING_FAN_SLOT_2      14
#define VID_GAMING_RGB_BLADE       0x8EA2B3
#define VID_GAMING_RGB_BLADE_MID   0x4F6478
#define VID_GAMING_RGB_BLADE_GAP   0x000000
#define VID_GAMING_RGB_LED_ON      0x47E87A
#define VID_GAMING_RGB_LED_DIM     0x1D7A44

#define VID_GAMING_ACT_LED_LEFT   213
#define VID_GAMING_ACT_LED_TOP     15
#define VID_GAMING_ACT_LED_RIGHT  223
#define VID_GAMING_ACT_LED_BOTTOM  17

#define VID_GAMING_LED_COUNT       16
#define VID_GAMING_LED_LEFT        99
#define VID_GAMING_LED_TOP        (SCREEN_HEIGHT - VID_GAMING_FOOTER_HEIGHT + 20)
#define VID_GAMING_LED_WIDTH       22
#define VID_GAMING_LED_HEIGHT       8
#define VID_GAMING_LED_PITCH       28

#define VID_GAMING_COLOR_LED_FRAME  3
#define VID_GAMING_COLOR_LED_OFF    8
#define VID_GAMING_COLOR_LED_ON    10


//
// Boot Splash-Screen Functions
//

CODE_SEG("INIT")
BOOLEAN
NTAPI
BootAnimInitialize(
    _In_ PLOADER_PARAMETER_BLOCK LoaderBlock,
    _In_ ULONG Count);

VOID
NTAPI
BootAnimTickProgressBar(
    _In_ ULONG SubPercentTimes100);

CODE_SEG("INIT")
VOID
NTAPI
InbvRotBarInit(VOID);

CODE_SEG("INIT")
VOID
NTAPI
DisplayBootBitmap(
    _In_ BOOLEAN TextMode);

CODE_SEG("INIT")
VOID
NTAPI
FinalizeBootLogo(VOID);

VOID
NTAPI
DisplayShutdownBitmap(VOID);

VOID
NTAPI
DisplayShutdownText(VOID);
