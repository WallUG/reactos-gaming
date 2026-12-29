/*
 * PROJECT:     ReactOS Gaming Task Manager
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Translation of the interface
 *
 * The program keeps its text in English in the code. Tr() replaces it when it
 * is drawn or formatted, so what is not in the table (names of processes and
 * devices, numbers) goes through as it is.
 */

#include "app.h"
#include "lang_es.h"

const WCHAR* Tr(const WCHAR* text)
{
    static int s_state;    /* 1: Spanish, 2: English */
    if (!s_state)
        s_state = PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_SPANISH ? 1 : 2;
    if (s_state == 2 || !text)
        return text;

    int low = 0, high = _countof(s_spanish) - 1;
    while (low <= high)
    {
        int mid = (low + high) / 2;
        int order = wcscmp(text, s_spanish[mid].en);
        if (!order)
            return s_spanish[mid].tr;
        if (order < 0)
            high = mid - 1;
        else
            low = mid + 1;
    }
    return text;
}
