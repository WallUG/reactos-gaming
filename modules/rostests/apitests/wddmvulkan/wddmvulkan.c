/*
 * PROJECT:     ReactOS api tests
 * LICENSE:     MIT (https://spdx.org/licenses/MIT)
 * PURPOSE:     Tests for the translation of the WDDM commands to Vulkan
 * COPYRIGHT:   Copyright 2026 Gustavo Garcia <gustavo.garciagom@ug.edu.ec>
 */

#include <apitest.h>
#include <ndk/umtypes.h>
#include <ntstatus.h>
#include <reactos/rddm/wddm_vulkan.h>

static
void
Test_FillBuffer(void)
{
    WDDM_VULKAN_FILL_BUFFER Fill;
    WDDM_VULKAN_COMMAND_RECORD Record;

    RtlZeroMemory(&Fill, sizeof(Fill));
    Fill.Buffer = 0x1000;
    Fill.Offset = 0x40;
    Fill.Size = 0x200;
    Fill.Data = 0xAB;

    ok(WddmVulkanTranslateCommand(WDDM_VULKAN_COMMAND_FILL_BUFFER, &Fill, sizeof(Fill), &Record) == STATUS_SUCCESS,
       "The translation of FillBuffer failed\n");
    ok(Record.Type == WDDM_VULKAN_COMMAND_FILL_BUFFER, "Wrong type: %u\n", Record.Type);
    ok(Record.Size == sizeof(Record), "Wrong size: %u\n", Record.Size);
    ok(Record.Argument[0] == Fill.Buffer, "Wrong buffer: %llx\n", Record.Argument[0]);
    ok(Record.Argument[1] == Fill.Offset, "Wrong offset: %llx\n", Record.Argument[1]);
    ok(Record.Argument[2] == Fill.Size, "Wrong size: %llx\n", Record.Argument[2]);
    ok(Record.Argument[3] == Fill.Data, "Wrong data: %llx\n", Record.Argument[3]);
    ok(WddmVulkanCommandArgumentCount(WDDM_VULKAN_COMMAND_FILL_BUFFER) == 4,
       "Wrong number of arguments for FillBuffer\n");

    Fill.Size = 0;
    ok(WddmVulkanTranslateCommand(WDDM_VULKAN_COMMAND_FILL_BUFFER, &Fill, sizeof(Fill), &Record) == STATUS_INVALID_PARAMETER,
       "A FillBuffer of size zero was accepted\n");

    Fill.Size = 0x200;
    Fill.Offset = 0xFFFFFFFFFFFFFFFFULL;
    ok(WddmVulkanTranslateCommand(WDDM_VULKAN_COMMAND_FILL_BUFFER, &Fill, sizeof(Fill), &Record) == STATUS_INVALID_PARAMETER,
       "A FillBuffer that overflows was accepted\n");
}

static
void
Test_PipelineBarrier(void)
{
    WDDM_VULKAN_PIPELINE_BARRIER Barrier;
    WDDM_VULKAN_COMMAND_RECORD Record;

    RtlZeroMemory(&Barrier, sizeof(Barrier));
    Barrier.SrcStageMask = 0x1;
    Barrier.DstStageMask = 0x2;
    Barrier.AccessMask = 0x4;
    Barrier.SrcQueueFamilyIndex = 0;
    Barrier.DstQueueFamilyIndex = 1;

    ok(WddmVulkanTranslateCommand(WDDM_VULKAN_COMMAND_PIPELINE_BARRIER, &Barrier, sizeof(Barrier), &Record) == STATUS_SUCCESS,
       "The translation of PipelineBarrier failed\n");
    ok(Record.Type == WDDM_VULKAN_COMMAND_PIPELINE_BARRIER, "Wrong type: %u\n", Record.Type);
    ok(Record.Argument[0] == Barrier.SrcStageMask, "Wrong source stage: %llx\n", Record.Argument[0]);
    ok(Record.Argument[1] == Barrier.DstStageMask, "Wrong destination stage: %llx\n", Record.Argument[1]);
    ok(Record.Argument[2] == Barrier.AccessMask, "Wrong access mask: %llx\n", Record.Argument[2]);
    ok(Record.Argument[3] == Barrier.SrcQueueFamilyIndex, "Wrong source family: %llx\n", Record.Argument[3]);
    ok(Record.Argument[4] == Barrier.DstQueueFamilyIndex, "Wrong destination family: %llx\n", Record.Argument[4]);
    ok(WddmVulkanCommandArgumentCount(WDDM_VULKAN_COMMAND_PIPELINE_BARRIER) == 5,
       "Wrong number of arguments for PipelineBarrier\n");

    Barrier.DstStageMask = 0;
    ok(WddmVulkanTranslateCommand(WDDM_VULKAN_COMMAND_PIPELINE_BARRIER, &Barrier, sizeof(Barrier), &Record) == STATUS_INVALID_PARAMETER,
       "A PipelineBarrier without destination stage was accepted\n");
}

static
void
Test_WriteTimestamp(void)
{
    WDDM_VULKAN_WRITE_TIMESTAMP Timestamp;
    WDDM_VULKAN_COMMAND_RECORD Record;

    RtlZeroMemory(&Timestamp, sizeof(Timestamp));
    Timestamp.Buffer = 0x2000;
    Timestamp.Offset = 0x8;
    Timestamp.Value = 0;
    Timestamp.PipelineStage = 0x10;

    ok(WddmVulkanTranslateCommand(WDDM_VULKAN_COMMAND_WRITE_TIMESTAMP, &Timestamp, sizeof(Timestamp), &Record) == STATUS_SUCCESS,
       "The translation of WriteTimestamp failed\n");
    ok(Record.Type == WDDM_VULKAN_COMMAND_WRITE_TIMESTAMP, "Wrong type: %u\n", Record.Type);
    ok(Record.Argument[0] == Timestamp.Buffer, "Wrong buffer: %llx\n", Record.Argument[0]);
    ok(Record.Argument[1] == Timestamp.Offset, "Wrong offset: %llx\n", Record.Argument[1]);
    ok(Record.Argument[2] == Timestamp.Value, "Wrong value: %llx\n", Record.Argument[2]);
    ok(Record.Argument[3] == Timestamp.PipelineStage, "Wrong stage: %llx\n", Record.Argument[3]);
    ok(WddmVulkanCommandArgumentCount(WDDM_VULKAN_COMMAND_WRITE_TIMESTAMP) == 4,
       "Wrong number of arguments for WriteTimestamp\n");

    Timestamp.Buffer = 0;
    ok(WddmVulkanTranslateCommand(WDDM_VULKAN_COMMAND_WRITE_TIMESTAMP, &Timestamp, sizeof(Timestamp), &Record) == STATUS_INVALID_PARAMETER,
       "A WriteTimestamp without buffer was accepted\n");
}

static
void
Test_Errors(void)
{
    WDDM_VULKAN_FILL_BUFFER Fill;
    WDDM_VULKAN_COMMAND_RECORD Record;

    RtlZeroMemory(&Fill, sizeof(Fill));
    Fill.Buffer = 0x1000;
    Fill.Size = 0x10;

    ok(WddmVulkanTranslateCommand(WDDM_VULKAN_COMMAND_FILL_BUFFER, NULL, sizeof(Fill), &Record) == STATUS_INVALID_PARAMETER,
       "A null command was accepted\n");
    ok(WddmVulkanTranslateCommand(WDDM_VULKAN_COMMAND_FILL_BUFFER, &Fill, 4, &Record) == STATUS_INVALID_PARAMETER,
       "A command with the wrong size was accepted\n");
    ok(WddmVulkanTranslateCommand(WDDM_VULKAN_COMMAND_FILL_BUFFER, &Fill, sizeof(Fill), NULL) == STATUS_INVALID_PARAMETER,
       "A null record was accepted\n");
    ok(WddmVulkanTranslateCommand((WDDM_VULKAN_COMMAND_TYPE)99, &Fill, sizeof(Fill), &Record) == STATUS_NOT_SUPPORTED,
       "An unknown command was accepted\n");
    ok(strcmp(WddmVulkanCommandTypeName((WDDM_VULKAN_COMMAND_TYPE)99), "Unknown") == 0,
       "The name of an unknown command is wrong\n");
    ok(strcmp(WddmVulkanCommandTypeName(WDDM_VULKAN_COMMAND_FILL_BUFFER), "FillBuffer") == 0,
       "The name of FillBuffer is wrong\n");
}

START_TEST(WddmVulkan)
{
    Test_FillBuffer();
    Test_PipelineBarrier();
    Test_WriteTimestamp();
    Test_Errors();
}
