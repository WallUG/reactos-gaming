/*
 * ReactOS Generic Framebuffer display driver
 *
 * Copyright (C) 2004 Filip Navara
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License along
 * with this program; if not, write to the Free Software Foundation, Inc.,
 * 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA.
 */

#include "framebuf.h"

#define FB_SHADOW_HOOKS \
   (HOOK_BITBLT | \
    HOOK_COPYBITS | \
    HOOK_ALPHABLEND | \
    HOOK_STRETCHBLT | \
    HOOK_STRETCHBLTROP | \
    HOOK_TRANSPARENTBLT | \
    HOOK_GRADIENTFILL | \
    HOOK_LINETO | \
    HOOK_PAINT)

static __inline PPDEV
FbGetShadowPdev(
   IN SURFOBJ *pso)
{
   if (pso != NULL && pso->iType == STYPE_DEVICE && pso->dhsurf != NULL)
   {
      PPDEV ppdev = (PPDEV)pso->dhsurf;
      if (ppdev->pShadowSurf != NULL)
      {
         return ppdev;
      }
   }
   return NULL;
}

VOID
FbFlushRect(
   IN PPDEV ppdev,
   IN const RECTL *prcl,
   IN CLIPOBJ *pco)
{
   RECTL rc;
   LONG tmp;
   ULONG bytesPerPixel;
   ULONG stride;
   ULONG rowBytes;
   ULONG height;
   PUCHAR src;
   PUCHAR dst;

   if (ppdev == NULL || ppdev->ShadowPtr == NULL || ppdev->ScreenPtr == NULL)
   {
      return;
   }

   if (prcl != NULL)
   {
      rc = *prcl;
      if (rc.left > rc.right)
      {
         tmp = rc.left;
         rc.left = rc.right;
         rc.right = tmp;
      }
      if (rc.top > rc.bottom)
      {
         tmp = rc.top;
         rc.top = rc.bottom;
         rc.bottom = tmp;
      }
   }
   else
   {
      rc.left = 0;
      rc.top = 0;
      rc.right = (LONG)ppdev->ScreenWidth;
      rc.bottom = (LONG)ppdev->ScreenHeight;
   }

   if (pco != NULL && pco->iDComplexity != DC_TRIVIAL)
   {
      if (pco->rclBounds.left > rc.left) rc.left = pco->rclBounds.left;
      if (pco->rclBounds.top > rc.top) rc.top = pco->rclBounds.top;
      if (pco->rclBounds.right < rc.right) rc.right = pco->rclBounds.right;
      if (pco->rclBounds.bottom < rc.bottom) rc.bottom = pco->rclBounds.bottom;
   }

   if (rc.left < 0) rc.left = 0;
   if (rc.top < 0) rc.top = 0;
   if (rc.right > (LONG)ppdev->ScreenWidth) rc.right = (LONG)ppdev->ScreenWidth;
   if (rc.bottom > (LONG)ppdev->ScreenHeight) rc.bottom = (LONG)ppdev->ScreenHeight;

   if (rc.left >= rc.right || rc.top >= rc.bottom)
   {
      return;
   }

   bytesPerPixel = ppdev->BitsPerPixel >> 3;
   stride = ppdev->ScreenDelta;
   rowBytes = (ULONG)(rc.right - rc.left) * bytesPerPixel;
   height = (ULONG)(rc.bottom - rc.top);

   src = (PUCHAR)ppdev->ShadowPtr + (ULONG)rc.top * stride + (ULONG)rc.left * bytesPerPixel;
   dst = (PUCHAR)ppdev->ScreenPtr + (ULONG)rc.top * stride + (ULONG)rc.left * bytesPerPixel;

   /*
    * Write-only sequential transfer from cached RAM shadow buffer into
    * Write-Combining VRAM. Avoids uncached VRAM reads completely.
    */
   if (rc.left == 0 && rowBytes == stride)
   {
      memcpy(dst, src, (SIZE_T)height * stride);
   }
   else
   {
      while (height--)
      {
         memcpy(dst, src, rowBytes);
         src += stride;
         dst += stride;
      }
   }
}

BOOL APIENTRY
DrvBitBlt(
   IN SURFOBJ *psoTrg,
   IN SURFOBJ *psoSrc,
   IN SURFOBJ *psoMask,
   IN CLIPOBJ *pco,
   IN XLATEOBJ *pxlo,
   IN RECTL *prclTrg,
   IN POINTL *pptlSrc,
   IN POINTL *pptlMask,
   IN BRUSHOBJ *pbo,
   IN POINTL *pptlBrush,
   IN ROP4 rop4)
{
   PPDEV ppdevTrg = FbGetShadowPdev(psoTrg);
   PPDEV ppdevSrc = FbGetShadowPdev(psoSrc);
   BOOL res;

   if (ppdevTrg != NULL)
   {
      psoTrg = ppdevTrg->pShadowSurf;
   }
   if (ppdevSrc != NULL)
   {
      psoSrc = ppdevSrc->pShadowSurf;
   }

   res = EngBitBlt(psoTrg, psoSrc, psoMask, pco, pxlo,
                   prclTrg, pptlSrc, pptlMask, pbo, pptlBrush, rop4);

   if (res && ppdevTrg != NULL)
   {
      FbFlushRect(ppdevTrg, prclTrg, pco);
   }

   return res;
}

BOOL APIENTRY
DrvCopyBits(
   IN SURFOBJ *psoDest,
   IN SURFOBJ *psoSrc,
   IN CLIPOBJ *pco,
   IN XLATEOBJ *pxlo,
   IN RECTL *prclDest,
   IN POINTL *pptlSrc)
{
   PPDEV ppdevDest = FbGetShadowPdev(psoDest);
   PPDEV ppdevSrc = FbGetShadowPdev(psoSrc);
   BOOL res;

   if (ppdevDest != NULL)
   {
      psoDest = ppdevDest->pShadowSurf;
   }
   if (ppdevSrc != NULL)
   {
      psoSrc = ppdevSrc->pShadowSurf;
   }

   res = EngCopyBits(psoDest, psoSrc, pco, pxlo, prclDest, pptlSrc);

   if (res && ppdevDest != NULL)
   {
      FbFlushRect(ppdevDest, prclDest, pco);
   }

   return res;
}

BOOL APIENTRY
DrvAlphaBlend(
   IN SURFOBJ *psoDest,
   IN SURFOBJ *psoSrc,
   IN CLIPOBJ *pco,
   IN XLATEOBJ *pxlo,
   IN RECTL *prclDest,
   IN RECTL *prclSrc,
   IN BLENDOBJ *pBlendObj)
{
   PPDEV ppdevDest = FbGetShadowPdev(psoDest);
   PPDEV ppdevSrc = FbGetShadowPdev(psoSrc);
   BOOL res;

   if (ppdevDest != NULL)
   {
      psoDest = ppdevDest->pShadowSurf;
   }
   if (ppdevSrc != NULL)
   {
      psoSrc = ppdevSrc->pShadowSurf;
   }

   res = EngAlphaBlend(psoDest, psoSrc, pco, pxlo, prclDest, prclSrc, pBlendObj);

   if (res && ppdevDest != NULL)
   {
      FbFlushRect(ppdevDest, prclDest, pco);
   }

   return res;
}

BOOL APIENTRY
DrvStretchBlt(
   IN SURFOBJ *psoDest,
   IN SURFOBJ *psoSrc,
   IN SURFOBJ *psoMask,
   IN CLIPOBJ *pco,
   IN XLATEOBJ *pxlo,
   IN COLORADJUSTMENT *pca,
   IN POINTL *pptlHTOrg,
   IN RECTL *prclDest,
   IN RECTL *prclSrc,
   IN POINTL *pptlMask,
   IN ULONG iMode)
{
   PPDEV ppdevDest = FbGetShadowPdev(psoDest);
   PPDEV ppdevSrc = FbGetShadowPdev(psoSrc);
   BOOL res;

   if (ppdevDest != NULL)
   {
      psoDest = ppdevDest->pShadowSurf;
   }
   if (ppdevSrc != NULL)
   {
      psoSrc = ppdevSrc->pShadowSurf;
   }

   res = EngStretchBlt(psoDest, psoSrc, psoMask, pco, pxlo, pca, pptlHTOrg,
                       prclDest, prclSrc, pptlMask, iMode);

   if (res && ppdevDest != NULL)
   {
      FbFlushRect(ppdevDest, prclDest, pco);
   }

   return res;
}

BOOL APIENTRY
DrvStretchBltROP(
   IN SURFOBJ *psoDest,
   IN SURFOBJ *psoSrc,
   IN SURFOBJ *psoMask,
   IN CLIPOBJ *pco,
   IN XLATEOBJ *pxlo,
   IN COLORADJUSTMENT *pca,
   IN POINTL *pptlHTOrg,
   IN RECTL *prclDest,
   IN RECTL *prclSrc,
   IN POINTL *pptlMask,
   IN ULONG iMode,
   IN BRUSHOBJ *pbo,
   IN ROP4 rop4)
{
   PPDEV ppdevDest = FbGetShadowPdev(psoDest);
   PPDEV ppdevSrc = FbGetShadowPdev(psoSrc);
   BOOL res;

   if (ppdevDest != NULL)
   {
      psoDest = ppdevDest->pShadowSurf;
   }
   if (ppdevSrc != NULL)
   {
      psoSrc = ppdevSrc->pShadowSurf;
   }

   res = EngStretchBltROP(psoDest, psoSrc, psoMask, pco, pxlo, pca, pptlHTOrg,
                          prclDest, prclSrc, pptlMask, iMode, pbo, rop4);

   if (res && ppdevDest != NULL)
   {
      FbFlushRect(ppdevDest, prclDest, pco);
   }

   return res;
}

BOOL APIENTRY
DrvTransparentBlt(
   IN SURFOBJ *psoDest,
   IN SURFOBJ *psoSrc,
   IN CLIPOBJ *pco,
   IN XLATEOBJ *pxlo,
   IN RECTL *prclDest,
   IN RECTL *prclSrc,
   IN ULONG iTransColor,
   IN ULONG ulReserved)
{
   PPDEV ppdevDest = FbGetShadowPdev(psoDest);
   PPDEV ppdevSrc = FbGetShadowPdev(psoSrc);
   BOOL res;

   if (ppdevDest != NULL)
   {
      psoDest = ppdevDest->pShadowSurf;
   }
   if (ppdevSrc != NULL)
   {
      psoSrc = ppdevSrc->pShadowSurf;
   }

   res = EngTransparentBlt(psoDest, psoSrc, pco, pxlo, prclDest, prclSrc,
                           iTransColor, ulReserved);

   if (res && ppdevDest != NULL)
   {
      FbFlushRect(ppdevDest, prclDest, pco);
   }

   return res;
}

BOOL APIENTRY
DrvGradientFill(
   IN SURFOBJ *psoDest,
   IN CLIPOBJ *pco,
   IN XLATEOBJ *pxlo,
   IN TRIVERTEX *pVertex,
   IN ULONG nVertex,
   IN PVOID pMesh,
   IN ULONG nMesh,
   IN RECTL *prclExtents,
   IN POINTL *pptlDitherOrg,
   IN ULONG ulMode)
{
   PPDEV ppdevDest = FbGetShadowPdev(psoDest);
   BOOL res;

   if (ppdevDest != NULL)
   {
      psoDest = ppdevDest->pShadowSurf;
   }

   res = EngGradientFill(psoDest, pco, pxlo, pVertex, nVertex, pMesh, nMesh,
                         prclExtents, pptlDitherOrg, ulMode);

   if (res && ppdevDest != NULL)
   {
      FbFlushRect(ppdevDest, prclExtents, pco);
   }

   return res;
}

BOOL APIENTRY
DrvLineTo(
   IN SURFOBJ *pso,
   IN CLIPOBJ *pco,
   IN BRUSHOBJ *pbo,
   IN LONG x1,
   IN LONG y1,
   IN LONG x2,
   IN LONG y2,
   IN RECTL *prclBounds,
   IN MIX mix)
{
   PPDEV ppdevDest = FbGetShadowPdev(pso);
   BOOL res;

   if (ppdevDest != NULL)
   {
      pso = ppdevDest->pShadowSurf;
   }

   res = EngLineTo(pso, pco, pbo, x1, y1, x2, y2, prclBounds, mix);

   if (res && ppdevDest != NULL)
   {
      RECTL rcLine;
      rcLine.left = min(x1, x2);
      rcLine.top = min(y1, y2);
      rcLine.right = max(x1, x2) + 1;
      rcLine.bottom = max(y1, y2) + 1;
      FbFlushRect(ppdevDest, &rcLine, pco);
   }

   return res;
}

BOOL APIENTRY
DrvPaint(
   IN SURFOBJ *pso,
   IN CLIPOBJ *pco,
   IN BRUSHOBJ *pbo,
   IN POINTL *pptlBrushOrg,
   IN MIX mix)
{
   PPDEV ppdevDest = FbGetShadowPdev(pso);
   BOOL res;

   if (ppdevDest != NULL)
   {
      pso = ppdevDest->pShadowSurf;
   }

   res = EngPaint(pso, pco, pbo, pptlBrushOrg, mix);

   if (res && ppdevDest != NULL)
   {
      FbFlushRect(ppdevDest, pco ? &pco->rclBounds : NULL, pco);
   }

   return res;
}

/*
 * DrvEnableSurface
 *
 * Create engine bitmap around frame buffer and set the video mode requested
 * when PDEV was initialized.
 *
 * Status
 *    @implemented
 */

HSURF APIENTRY
DrvEnableSurface(
   IN DHPDEV dhpdev)
{
   PPDEV ppdev = (PPDEV)dhpdev;
   HSURF hSurface;
   ULONG BitmapType;
   SIZEL ScreenSize;
   VIDEO_MEMORY VideoMemory;
   VIDEO_MEMORY_INFORMATION VideoMemoryInfo;
   ULONG ulTemp;

   /*
    * Set video mode of our adapter.
    */

   if (EngDeviceIoControl(ppdev->hDriver, IOCTL_VIDEO_SET_CURRENT_MODE,
                          &(ppdev->ModeIndex), sizeof(ULONG), NULL, 0,
                          &ulTemp))
   {
      return NULL;
   }

   /*
    * Map the framebuffer into our memory.
    */

   VideoMemory.RequestedVirtualAddress = NULL;
   if (EngDeviceIoControl(ppdev->hDriver, IOCTL_VIDEO_MAP_VIDEO_MEMORY,
                          &VideoMemory, sizeof(VIDEO_MEMORY),
                          &VideoMemoryInfo, sizeof(VIDEO_MEMORY_INFORMATION),
                          &ulTemp))
   {
      return NULL;
   }

   ppdev->ScreenPtr = VideoMemoryInfo.FrameBufferBase;

   switch (ppdev->BitsPerPixel)
   {
      case 8:
         IntSetPalette(dhpdev, ppdev->PaletteEntries, 0, 256);
         BitmapType = BMF_8BPP;
         break;

      case 16:
         BitmapType = BMF_16BPP;
         break;

      case 24:
         BitmapType = BMF_24BPP;
         break;

      case 32:
         BitmapType = BMF_32BPP;
         break;

      default:
         return NULL;
   }

   ppdev->iDitherFormat = BitmapType;

   ScreenSize.cx = ppdev->ScreenWidth;
   ScreenSize.cy = ppdev->ScreenHeight;

   /*
    * Allocate a cached RAM shadow framebuffer so all GDI read-modify-write
    * operations (AlphaBlend, text anti-aliasing, scrolling, cursor save-under)
    * run in cached system RAM instead of reading from uncached/WC VRAM.
    */
   ppdev->ShadowPtr = NULL;
   ppdev->hShadowSurf = NULL;
   ppdev->pShadowSurf = NULL;

   if (ppdev->ScreenDelta > 0 && ppdev->ScreenHeight > 0)
   {
      SIZE_T ShadowSize = (SIZE_T)ppdev->ScreenDelta * ppdev->ScreenHeight;
      ppdev->ShadowPtr = EngAllocMem(FL_ZERO_MEMORY, ShadowSize, ALLOC_TAG);
   }

   if (ppdev->ShadowPtr != NULL)
   {
      ppdev->hShadowSurf = (HSURF)EngCreateBitmap(ScreenSize,
                                                  ppdev->ScreenDelta,
                                                  BitmapType,
                                                  BMF_TOPDOWN,
                                                  ppdev->ShadowPtr);
      if (ppdev->hShadowSurf != NULL)
      {
         ppdev->pShadowSurf = EngLockSurface(ppdev->hShadowSurf);
      }

      if (ppdev->pShadowSurf != NULL)
      {
         hSurface = EngCreateDeviceSurface((DHSURF)ppdev, ScreenSize, BitmapType);
         if (hSurface != NULL)
         {
            if (EngAssociateSurface(hSurface, ppdev->hDevEng, FB_SHADOW_HOOKS))
            {
               ppdev->hSurfEng = hSurface;
               FbFlushRect(ppdev, NULL, NULL);
               return hSurface;
            }
            EngDeleteSurface(hSurface);
         }
      }

      /* Clean up partial shadow allocation before falling back to direct VRAM */
      if (ppdev->pShadowSurf != NULL)
      {
         EngUnlockSurface(ppdev->pShadowSurf);
         ppdev->pShadowSurf = NULL;
      }
      if (ppdev->hShadowSurf != NULL)
      {
         EngDeleteSurface(ppdev->hShadowSurf);
         ppdev->hShadowSurf = NULL;
      }
      EngFreeMem(ppdev->ShadowPtr);
      ppdev->ShadowPtr = NULL;
   }

   /*
    * Fallback: direct VRAM engine bitmap if shadow allocation failed.
    */
   hSurface = (HSURF)EngCreateBitmap(ScreenSize, ppdev->ScreenDelta, BitmapType,
                                     (ppdev->ScreenDelta > 0) ? BMF_TOPDOWN : 0,
                                     ppdev->ScreenPtr);
   if (hSurface == NULL)
   {
      return NULL;
   }

   /*
    * Associate the surface with our device.
    */

   if (!EngAssociateSurface(hSurface, ppdev->hDevEng, 0))
   {
      EngDeleteSurface(hSurface);
      return NULL;
   }

   ppdev->hSurfEng = hSurface;

   return hSurface;
}

/*
 * DrvDisableSurface
 *
 * Used by GDI to notify a driver that the surface created by DrvEnableSurface
 * for the current device is no longer needed.
 *
 * Status
 *    @implemented
 */

VOID APIENTRY
DrvDisableSurface(
   IN DHPDEV dhpdev)
{
   DWORD ulTemp;
   VIDEO_MEMORY VideoMemory;
   PPDEV ppdev = (PPDEV)dhpdev;

   if (ppdev->pShadowSurf != NULL)
   {
      EngUnlockSurface(ppdev->pShadowSurf);
      ppdev->pShadowSurf = NULL;
   }

   if (ppdev->hShadowSurf != NULL)
   {
      EngDeleteSurface(ppdev->hShadowSurf);
      ppdev->hShadowSurf = NULL;
   }

   if (ppdev->hSurfEng != NULL)
   {
      EngDeleteSurface(ppdev->hSurfEng);
      ppdev->hSurfEng = NULL;
   }

   if (ppdev->ShadowPtr != NULL)
   {
      EngFreeMem(ppdev->ShadowPtr);
      ppdev->ShadowPtr = NULL;
   }

#ifdef EXPERIMENTAL_MOUSE_CURSOR_SUPPORT
   /* Clear all mouse pointer surfaces. */
   DrvSetPointerShape(NULL, NULL, NULL, NULL, 0, 0, 0, 0, NULL, 0);
#endif

   /*
    * Unmap the framebuffer.
    */

   VideoMemory.RequestedVirtualAddress = ((PPDEV)dhpdev)->ScreenPtr;
   EngDeviceIoControl(((PPDEV)dhpdev)->hDriver, IOCTL_VIDEO_UNMAP_VIDEO_MEMORY,
                      &VideoMemory, sizeof(VIDEO_MEMORY), NULL, 0, &ulTemp);
}

/*
 * DrvAssertMode
 *
 * Sets the mode of the specified physical device to either the mode specified
 * when the PDEV was initialized or to the default mode of the hardware.
 *
 * Status
 *    @implemented
 */

BOOL APIENTRY
DrvAssertMode(
   IN DHPDEV dhpdev,
   IN BOOL bEnable)
{
   PPDEV ppdev = (PPDEV)dhpdev;
   ULONG ulTemp;

   if (bEnable)
   {
      /*
       * Reinitialize the device to a clean state.
       */
      if (EngDeviceIoControl(ppdev->hDriver, IOCTL_VIDEO_SET_CURRENT_MODE,
                             &(ppdev->ModeIndex), sizeof(ULONG), NULL, 0,
                             &ulTemp))
      {
          /* We failed, bail out */
          return FALSE;
      }
      if (ppdev->BitsPerPixel == 8)
      {
	     IntSetPalette(dhpdev, ppdev->PaletteEntries, 0, 256);
      }

      if (ppdev->ShadowPtr != NULL)
      {
         FbFlushRect(ppdev, NULL, NULL);
      }

      return TRUE;
   }
   else
   {
      /*
       * Call the miniport driver to reset the device to a known state.
       */
      return !EngDeviceIoControl(ppdev->hDriver, IOCTL_VIDEO_RESET_DEVICE,
                                 NULL, 0, NULL, 0, &ulTemp);
   }
}
