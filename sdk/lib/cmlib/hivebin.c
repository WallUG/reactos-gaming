/*
 * PROJECT:   Registry manipulation library
 * LICENSE:   GPL - See COPYING in the top level directory
 * COPYRIGHT: Copyright 2005 Filip Navara <navaraf@reactos.org>
 *            Copyright 2005 Hartmut Birr
 *            Copyright 2001 - 2005 Eric Kohl
 */

#include "cmlib.h"

#if defined(CMLIB_HOST) || defined(_BLDR_)
#define HvpMemoryBarrier()
#else
#define HvpMemoryBarrier() KeMemoryBarrier()
#endif

PHBIN CMAPI
HvpAddBin(
    PHHIVE RegistryHive,
    ULONG Size,
    HSTORAGE_TYPE Storage)
{
    PHMAP_ENTRY BlockList;
    ULONG Capacity;
    PHBIN Bin;
    ULONG BinSize;
    ULONG i;
    ULONG BitmapSize;
    ULONG BlockCount;
    ULONG OldBlockListSize;
    PHCELL Block;

    BinSize = ROUND_UP(Size + sizeof(HBIN), HBLOCK_SIZE);
    BlockCount = BinSize / HBLOCK_SIZE;

    Bin = RegistryHive->Allocate(BinSize, TRUE, TAG_CM);
    if (Bin == NULL)
        return NULL;
    RtlZeroMemory(Bin, BinSize);

    Bin->Signature = HV_HBIN_SIGNATURE;
    Bin->FileOffset = RegistryHive->Storage[Storage].Length *
                      HBLOCK_SIZE;
    Bin->Size = BinSize;

    /*
     * Grow the block list if it is full. Other threads look up their cells in it
     * without a lock, so the previous list stays valid until the hive is freed.
     * The size doubles: all the previous ones together are smaller than this.
     */
    OldBlockListSize = RegistryHive->Storage[Storage].Length;
    BlockList = RegistryHive->Storage[Storage].BlockList;
    if (OldBlockListSize + BlockCount > RegistryHive->Storage[Storage].BlockListCapacity)
    {
        Capacity = OldBlockListSize + (BlockCount > OldBlockListSize ? BlockCount : OldBlockListSize);
        BlockList = RegistryHive->Allocate(sizeof(HMAP_ENTRY) * (Capacity + 1),
                                           TRUE,
                                           TAG_CM);
        if (BlockList == NULL)
        {
            RegistryHive->Free(Bin, 0);
            return NULL;
        }

        if (OldBlockListSize > 0)
        {
            RtlCopyMemory(BlockList, RegistryHive->Storage[Storage].BlockList,
                          OldBlockListSize * sizeof(HMAP_ENTRY));
        }

        /* The entry after the last one links the previous list */
        BlockList[Capacity].BlockAddress = (ULONG_PTR)RegistryHive->Storage[Storage].BlockList;
        BlockList[Capacity].BinAddress = RegistryHive->Storage[Storage].BlockListCapacity;
        RegistryHive->Storage[Storage].BlockListCapacity = Capacity;
    }

    for (i = 0; i < BlockCount; i++)
    {
        BlockList[OldBlockListSize + i].BlockAddress = ((ULONG_PTR)Bin + (i * HBLOCK_SIZE));
        BlockList[OldBlockListSize + i].BinAddress = (ULONG_PTR)Bin;
    }

    /* The list is complete: now the others can see it */
    HvpMemoryBarrier();
    RegistryHive->Storage[Storage].BlockList = BlockList;
    RegistryHive->Storage[Storage].Length += BlockCount;

    /* Initialize a free block in this heap. */
    Block = (PHCELL)(Bin + 1);
    Block->Size = (LONG)(BinSize - sizeof(HBIN));

    if (Storage == Stable)
    {
        /* Calculate bitmap size in bytes (always a multiple of 32 bits). */
        BitmapSize = ROUND_UP(RegistryHive->Storage[Stable].Length,
                              sizeof(ULONG) * 8) / 8;

        /* Grow bitmap if necessary. */
        if (BitmapSize > RegistryHive->DirtyVector.SizeOfBitMap / 8)
        {
            PULONG BitmapBuffer;

            BitmapBuffer = RegistryHive->Allocate(BitmapSize, TRUE, TAG_CM);
            RtlZeroMemory(BitmapBuffer, BitmapSize);
            if (RegistryHive->DirtyVector.SizeOfBitMap > 0)
            {
                ASSERT(RegistryHive->DirtyVector.Buffer);
                RtlCopyMemory(BitmapBuffer,
                              RegistryHive->DirtyVector.Buffer,
                              RegistryHive->DirtyVector.SizeOfBitMap / 8);
                RegistryHive->Free(RegistryHive->DirtyVector.Buffer, 0);
            }
            RtlInitializeBitMap(&RegistryHive->DirtyVector, BitmapBuffer,
                                BitmapSize * 8);
        }

        /* Mark new bin dirty. */
        RtlSetBits(&RegistryHive->DirtyVector,
                   Bin->FileOffset / HBLOCK_SIZE,
                   BlockCount);

        /* Update size in the base block */
        RegistryHive->BaseBlock->Length += BinSize;
    }

    return Bin;
}
