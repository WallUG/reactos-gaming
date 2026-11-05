/*
 * PROJECT:         ReactOS Kernel
 * LICENSE:         GPL - See COPYING in the top level directory
 * FILE:            ntoskrnl/ke/i386/chkstk.c
 * PURPOSE:         Stack probe helper exported by the kernel
 * PROGRAMMERS:     ReactOS team
 */

/* INCLUDES ******************************************************************/

#include <ntoskrnl.h>
#define NDEBUG
#include <debug.h>

/* FUNCTIONS ******************************************************************/

/*
 * @implemented
 * _chkstk: la ayuda de sondeo de pila que usan los drivers compilados con
 * MSVC cuando reservan mucho espacio en la pila de golpe.
 *
 * El compilador genera:
 *
 *     sub esp, <tamano>
 *     call _chkstk
 *
 * o sea que el llamante ya ha restado el espacio de la pila y ha empujado la
 * direccion de retorno. El tamano que hay que sondear esta en [esp+4], y lo
 * que hay que hacer es tocar todas las paginas que van desde la pila actual
 * hasta ese limite: si no, el guardian de pila falla cuando el.driver las
 * toca mas adelante.
 *
 * La funcion no devuelve nada: el marco de la pila ya esta preparado por el
 * llamante, asi que solo se sondea y se vuelve.
 */
VOID
NTAPI
_chkstk(VOID)
{
    ULONG_PTR Bottom;
    ULONG_PTR Size;
    volatile ULONG_PTR *Probe;

    /* La direccion de retorno esta en la pila; detras de ella, el tamano. */
    Bottom = (ULONG_PTR)_AddressOfReturnAddress();
    Size = *(ULONG_PTR *)(Bottom + sizeof(ULONG_PTR));

    if (Size == 0)
    {
        return;
    }

    /* Se empieza por la pagina del limite inferior, alineada hacia abajo. */
    Probe = (volatile ULONG_PTR *)((Bottom - Size) & ~((ULONG_PTR)PAGE_SIZE - 1));

    while ((ULONG_PTR)Probe < Bottom)
    {
        /* El solo hecho de leer la pagina la compromete. */
        (VOID)*Probe;
        Probe += PAGE_SIZE / sizeof(ULONG_PTR);
    }
}

/* EOF */
