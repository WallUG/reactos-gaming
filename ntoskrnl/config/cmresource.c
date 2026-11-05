/*
 * PROJECT:         ReactOS Kernel
 * LICENSE:         GPL - See COPYING in the top level directory
 * FILE:            ntoskrnl/config/cmresource.c
 * PURPOSE:         Configuration Manager - decoding of the hardware resources
 * PROGRAMMERS:     ReactOS team
 */

/* INCLUDES ******************************************************************/

#include <ntoskrnl.h>
#define NDEBUG
#include <debug.h>

/* FUNCTIONS ******************************************************************/

/*
 * @implemented
 * RtlCmDecodeMemIoResource: decodifica un descriptor de recurso de memoria o
 * de puerto de E/S ya asignado y devuelve su longitud real.
 *
 * Un descriptor plano guarda la longitud en un campo de 32 bits, asi que solo
 * puede describir regiones de hasta 4 GB. Los descriptores "Large" reutilizan
 * ese mismo campo para un valor mayor, descartando los bits bajos que se
 * saben que son cero; los Flags dicen cuantos se han descartado:
 *
 *     CM_RESOURCE_MEMORY_LARGE_40 (0x200)  el campo tiene los bits [39:8]   (<< 8)
 *     CM_RESOURCE_MEMORY_LARGE_48 (0x400)  el campo tiene los bits [47:16]  (<< 16)
 *     CM_RESOURCE_MEMORY_LARGE_64 (0x800)  el campo tiene los bits [63:32]  (<< 32)
 *
 * Esta es la misma funcion que hay en el RTL (sdk/lib/rtl/memres.c), pero la
 * del kernel es la que exporta ntoskrnl.exe: los drivers de Windows la
 * importan de ahi para saber el rango que les ha dado el firmware.
 */
ULONGLONG
NTAPI
RtlCmDecodeMemIoResource(
    _In_ PCM_PARTIAL_RESOURCE_DESCRIPTOR Descriptor,
    _Out_opt_ PULONGLONG Start)
{
    ULONG Encoded;

    if (!Descriptor)
    {
        return 0;
    }

    if (Start != NULL)
    {
        *Start = Descriptor->u.Generic.Start.QuadPart;
    }

    Encoded = Descriptor->u.Generic.Length;

    if (Descriptor->Type == CmResourceTypePort || Descriptor->Type == CmResourceTypeMemory)
    {
        return Encoded;
    }

    if (Descriptor->Flags & CM_RESOURCE_MEMORY_LARGE_64)
    {
        return (ULONGLONG)Encoded << 32;
    }

    if (Descriptor->Flags & CM_RESOURCE_MEMORY_LARGE_48)
    {
        return (ULONGLONG)Encoded << 16;
    }

    if (Descriptor->Flags & CM_RESOURCE_MEMORY_LARGE_40)
    {
        return (ULONGLONG)Encoded << 8;
    }

    return 0;
}

/* EOF */
