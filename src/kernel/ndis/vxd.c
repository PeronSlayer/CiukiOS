/* SPDX-License-Identifier: GPL-2.0-only
 * fx-ndis round 33: Windows 9x network VxDs in the isolated NDIS host (vxd.h). */
#include "vxd.h"
#include "scan.h"
#if __STDC_HOSTED__ || defined(__CIUKIOS__)
#include <string.h>
#else
#include <ciuki/kernel.h>
#endif

/* NDIS.VXD (Windows 98 SE, 166,037 bytes, DDK 4.00, device 0028h): the 162
 * entries of its DDB service table. kind: VXD_SHARED when the entry's code
 * (after the 5-byte jmp stubs NDIS.VXD routes them through) is the code its
 * NDIS.SYS export table names; VXD_REGISTER/VXD_TRIVIAL when that code is
 * "or eax,500h / clc / ret" (00h), "ret" (01h-04h, 61h) or "ret 4" (4Fh);
 * VXD_OWN otherwise. Names: the export's, else Ralf Brown's table 01292.
 * mac: the NDIS 3.0 full-MAC and protocol interface (NdisRegisterMac,
 * NdisRegisterAdapter, NdisInitializeInterrupt, NdisIndicateReceive, the
 * NdisComplete* indications, NdisOpenAdapter/NdisSend on the protocol side). */
static const struct vxd_service ndis_services[VXD_NDIS_SERVICES] = {
    {0x00,VXD_REGISTER,0,"NdisGetVersion"},
    {0x01,VXD_TRIVIAL,0,"NdisAllocateSpinLock"},
    {0x02,VXD_TRIVIAL,0,"NdisFreeSpinLock"},
    {0x03,VXD_TRIVIAL,0,"NdisAcquireSpinLock"},
    {0x04,VXD_TRIVIAL,0,"NdisReleaseSpinLock"},
    {0x05,VXD_OWN,0,"NdisOpenConfiguration"},
    {0x06,VXD_SHARED,0,"NdisReadConfiguration"},
    {0x07,VXD_SHARED,0,"NdisCloseConfiguration"},
    {0x08,VXD_SHARED,0,"NdisReadEisaSlotInformation"},
    {0x09,VXD_SHARED,0,"NdisReadMcaPosInformation"},
    {0x0a,VXD_OWN,0,"NdisAllocateMemory"},
    {0x0b,VXD_SHARED,0,"NdisFreeMemory"},
    {0x0c,VXD_OWN,0,"NdisSetTimer"},
    {0x0d,VXD_OWN,0,"NdisCancelTimer"},
    {0x0e,VXD_OWN,0,"NdisStallExecution"},
    {0x0f,VXD_OWN,1,"NdisInitializeInterrupt"},
    {0x10,VXD_OWN,1,"NdisRemoveInterrupt"},
    {0x11,VXD_OWN,1,"NdisSynchronizeWithInterrupt"},
    {0x12,VXD_OWN,0,"NdisOpenFile"},
    {0x13,VXD_SHARED,0,"NdisMapFile"},
    {0x14,VXD_SHARED,0,"NdisUnmapFile"},
    {0x15,VXD_SHARED,0,"NdisCloseFile"},
    {0x16,VXD_SHARED,0,"NdisAllocatePacketPool"},
    {0x17,VXD_SHARED,0,"NdisFreePacketPool"},
    {0x18,VXD_SHARED,0,"NdisAllocatePacket"},
    {0x19,VXD_OWN,0,"NdisReinitializePacket"},
    {0x1a,VXD_SHARED,0,"NdisFreePacket"},
    {0x1b,VXD_OWN,0,"NdisQueryPacket"},
    {0x1c,VXD_SHARED,0,"NdisAllocateBufferPool"},
    {0x1d,VXD_SHARED,0,"NdisFreeBufferPool"},
    {0x1e,VXD_SHARED,0,"NdisAllocateBuffer"},
    {0x1f,VXD_OWN,0,"NdisCopyBuffer"},
    {0x20,VXD_SHARED,0,"NdisFreeBuffer"},
    {0x21,VXD_SHARED,0,"NdisQueryBuffer"},
    {0x22,VXD_OWN,0,"NdisGetBufferPhysicalAddress"},
    {0x23,VXD_OWN,0,"NdisChainBufferAtFront"},
    {0x24,VXD_OWN,0,"NdisChainBufferAtBack"},
    {0x25,VXD_SHARED,0,"NdisUnchainBufferAtFront"},
    {0x26,VXD_SHARED,0,"NdisUnchainBufferAtBack"},
    {0x27,VXD_OWN,0,"NdisGetNextBuffer"},
    {0x28,VXD_SHARED,0,"NdisCopyFromPacketToPacket"},
    {0x29,VXD_OWN,1,"NdisRegisterProtocol"},
    {0x2a,VXD_SHARED,1,"NdisDeregisterProtocol"},
    {0x2b,VXD_OWN,1,"NdisOpenAdapter"},
    {0x2c,VXD_OWN,1,"NdisCloseAdapter"},
    {0x2d,VXD_SHARED,1,"NdisSend"},
    {0x2e,VXD_SHARED,1,"NdisTransferData"},
    {0x2f,VXD_SHARED,1,"NdisReset"},
    {0x30,VXD_OWN,1,"NdisRequest"},
    {0x31,VXD_OWN,0,"NdisInitializeWrapper"},
    {0x32,VXD_OWN,0,"NdisTerminateWrapper"},
    {0x33,VXD_OWN,1,"NdisRegisterMac"},
    {0x34,VXD_OWN,1,"NdisDeregisterMac"},
    {0x35,VXD_OWN,1,"NdisRegisterAdapter"},
    {0x36,VXD_OWN,1,"NdisDeregisterAdapter"},
    {0x37,VXD_SHARED,1,"NdisCompleteOpenAdapter"},
    {0x38,VXD_SHARED,1,"NdisCompleteCloseAdapter"},
    {0x39,VXD_OWN,1,"NdisCompleteSend"},
    {0x3a,VXD_OWN,1,"NdisCompleteTransferData"},
    {0x3b,VXD_OWN,1,"NdisCompleteReset"},
    {0x3c,VXD_OWN,1,"NdisCompleteRequest"},
    {0x3d,VXD_OWN,1,"NdisIndicateReceive"},
    {0x3e,VXD_OWN,1,"NdisIndicateReceiveComplete"},
    {0x3f,VXD_OWN,1,"NdisIndicateStatus"},
    {0x40,VXD_OWN,1,"NdisIndicateStatusComplete"},
    {0x41,VXD_SHARED,1,"NdisCompleteQueryStatistics"},
    {0x42,VXD_OWN,0,"NdisEqualString"},
    {0x43,VXD_OWN,0,"NdisRegisterAdapterShutdownHandler"},
    {0x44,VXD_SHARED,0,"NdisReadNetworkAddress"},
    {0x45,VXD_OWN,0,"NdisWriteErrorLogEntry"},
    {0x46,VXD_OWN,0,"NdisMapIoSpace"},
    {0x47,VXD_OWN,0,"NdisDeregisterAdapterShutdownHandler"},
    {0x48,VXD_OWN,0,"NdisAllocateSharedMemory"},
    {0x49,VXD_OWN,0,"NdisFreeSharedMemory"},
    {0x4a,VXD_OWN,0,0},
    {0x4b,VXD_SHARED,0,"NdisSetupDmaTransfer"},
    {0x4c,VXD_SHARED,0,"NdisCompleteDmaTransfer"},
    {0x4d,VXD_SHARED,0,"NdisMReadDmaCounter"},
    {0x4e,VXD_OWN,0,0},
    {0x4f,VXD_TRIVIAL,0,0},
    {0x50,VXD_OWN,0,0},
    {0x51,VXD_OWN,0,0},
    {0x52,VXD_SHARED,0,"NdisCompleteBindAdapter"},
    {0x53,VXD_SHARED,0,"NdisCompleteUnbindAdapter"},
    {0x54,VXD_OWN,0,0},
    {0x55,VXD_OWN,0,0},
    {0x56,VXD_OWN,0,0},
    {0x57,VXD_OWN,0,0},
    {0x58,VXD_OWN,0,0},
    {0x59,VXD_OWN,0,0},
    {0x5a,VXD_SHARED,0,"NdisImmediateReadPciSlotInformation"},
    {0x5b,VXD_SHARED,0,"NdisImmediateWritePciSlotInformation"},
    {0x5c,VXD_OWN,0,0},
    {0x5d,VXD_OWN,0,0},
    {0x5e,VXD_OWN,0,0},
    {0x5f,VXD_SHARED,0,"NdisQueryBufferOffset"},
    {0x60,VXD_OWN,0,0},
    {0x61,VXD_TRIVIAL,0,0},
    {0x62,VXD_SHARED,0,"NdisInitializeEvent"},
    {0x63,VXD_SHARED,0,"NdisSetEvent"},
    {0x64,VXD_SHARED,0,"NdisResetEvent"},
    {0x65,VXD_SHARED,0,"NdisWaitEvent"},
    {0x66,VXD_SHARED,0,"NdisReturnPackets"},
    {0x67,VXD_SHARED,0,"NdisQueryReceiveInformation"},
    {0x68,VXD_SHARED,0,"NdisCmRegisterAddressFamily"},
    {0x69,VXD_SHARED,0,"NdisClOpenAddressFamily"},
    {0x6a,VXD_SHARED,0,"NdisCmOpenAddressFamilyComplete"},
    {0x6b,VXD_SHARED,0,"NdisClCloseAddressFamily"},
    {0x6c,VXD_SHARED,0,"NdisCmCloseAddressFamilyComplete"},
    {0x6d,VXD_SHARED,0,"NdisClRegisterSap"},
    {0x6e,VXD_SHARED,0,"NdisCmRegisterSapComplete"},
    {0x6f,VXD_SHARED,0,"NdisClDeregisterSap"},
    {0x70,VXD_SHARED,0,"NdisCmDeregisterSapComplete"},
    {0x71,VXD_SHARED,0,"NdisClMakeCall"},
    {0x72,VXD_SHARED,0,"NdisCmMakeCallComplete"},
    {0x73,VXD_SHARED,0,"NdisCmDispatchIncomingCall"},
    {0x74,VXD_SHARED,0,"NdisClIncomingCallComplete"},
    {0x75,VXD_SHARED,0,"NdisCmDispatchCallConnected"},
    {0x76,VXD_SHARED,0,"NdisClModifyCallQoS"},
    {0x77,VXD_SHARED,0,"NdisCmModifyCallQoSComplete"},
    {0x78,VXD_SHARED,0,"NdisCmDispatchIncomingCallQoSChange"},
    {0x79,VXD_SHARED,0,"NdisClCloseCall"},
    {0x7a,VXD_SHARED,0,"NdisCmCloseCallComplete"},
    {0x7b,VXD_SHARED,0,"NdisCmDispatchIncomingCloseCall"},
    {0x7c,VXD_SHARED,0,"NdisClAddParty"},
    {0x7d,VXD_SHARED,0,"NdisCmAddPartyComplete"},
    {0x7e,VXD_SHARED,0,"NdisClDropParty"},
    {0x7f,VXD_SHARED,0,"NdisCmDropPartyComplete"},
    {0x80,VXD_SHARED,0,"NdisCmDispatchIncomingDropParty"},
    {0x81,VXD_SHARED,0,"NdisCoCreateVc"},
    {0x82,VXD_SHARED,0,"NdisCoDeleteVc"},
    {0x83,VXD_SHARED,0,"NdisCmActivateVc"},
    {0x84,VXD_SHARED,0,"NdisCmDeactivateVc"},
    {0x85,VXD_SHARED,0,"NdisCoRequest"},
    {0x86,VXD_SHARED,0,"NdisCoRequestComplete"},
    {0x87,VXD_SHARED,0,"NdisCoSendPackets"},
    {0x88,VXD_SHARED,0,"NdisInitAnsiString"},
    {0x89,VXD_SHARED,0,"NdisInitUnicodeString"},
    {0x8a,VXD_SHARED,0,"NdisAnsiStringToUnicodeString"},
    {0x8b,VXD_SHARED,0,"NdisUnicodeStringToAnsiString"},
    {0x8c,VXD_SHARED,0,"NdisWriteConfiguration"},
    {0x8d,VXD_SHARED,0,"NdisOpenConfigurationKeyByName"},
    {0x8e,VXD_SHARED,0,"NdisOpenConfigurationKeyByIndex"},
    {0x8f,VXD_SHARED,0,"NdisConvertStringToAtmAddress"},
    {0x90,VXD_SHARED,0,"NdisAllocateMemoryWithTag"},
    {0x91,VXD_SHARED,0,"NdisOpenGlobalConfiguration"},
    {0x92,VXD_SHARED,0,"NdisInterlockedIncrement"},
    {0x93,VXD_SHARED,0,"NdisInterlockedDecrement"},
    {0x94,VXD_SHARED,0,"NdisInterlockedAddUlong"},
    {0x95,VXD_SHARED,0,"NdisInterlockedInsertHeadList"},
    {0x96,VXD_SHARED,0,"NdisInterlockedInsertTailList"},
    {0x97,VXD_SHARED,0,"NdisInterlockedRemoveHeadList"},
    {0x98,VXD_SHARED,0,"NdisInterlockedPopEntryList"},
    {0x99,VXD_SHARED,0,"NdisInterlockedPushEntryList"},
    {0x9a,VXD_SHARED,0,"NdisWriteEventLogEntry"},
    {0x9b,VXD_SHARED,0,"NdisGetFirstBufferFromPacket"},
    {0x9c,VXD_SHARED,0,"NdisSendPackets"},
    {0x9d,VXD_SHARED,0,"NdisCompletePnPEvent"},
    {0x9e,VXD_SHARED,0,"NdisGetSystemUpTime"},
    {0x9f,VXD_OWN,0,0},
    {0xa0,VXD_SHARED,0,"NdisQueryAdapterInstanceName"},
    {0xa1,VXD_OWN,0,0},
};
static const struct { uint16_t id; const char *name; } devices[] = {
    {0x0001,"VMM"},
    {0x0002,"DEBUG"},
    {0x0003,"VPICD"},
    {0x0004,"VDMAD"},
    {0x0005,"VTD"},
    {0x0006,"V86MMGR"},
    {0x0007,"PageSwap"},
    {0x0009,"REBOOT"},
    {0x000a,"VDD"},
    {0x000b,"VSD"},
    {0x000c,"VMD"},
    {0x000d,"VKD"},
    {0x000e,"VCD"},
    {0x0010,"BlockDev"},
    {0x0011,"VMCPD"},
    {0x0012,"EBIOS"},
    {0x0014,"VNETBIOS"},
    {0x0015,"DOSMGR"},
    {0x0017,"SHELL"},
    {0x0018,"VMPoll"},
    {0x001a,"DOSNET"},
    {0x001b,"VFD"},
    {0x001c,"LoadHi"},
    {0x0020,"Int13"},
    {0x0021,"PAGEFILE"},
    {0x0026,"VPOWERD"},
    {0x0027,"VXDLDR"},
    {0x0028,"NDIS"},
    {0x002a,"VWIN32"},
    {0x002b,"VCOMM"},
    {0x002c,"SPOOLER"},
    {0x0032,"VSERVER"},
    {0x0033,"CONFIGMG"},
    {0x0034,"DWCFGMG.SYS"},
    {0x0036,"VFBACKUP"},
    {0x0037,"VMINI"},
    {0x0038,"VCOND"},
    {0x003d,"BIOS"},
    {0x003e,"WSOCK"},
    {0x0040,"IFSMgr"},
    {0x0041,"VCDFSD"},
    {0x0048,"PERF"},
    {0x004a,"MTRR"},
    {0x004b,"NTKERN"},
    {0x011f,"VFLATD"},
    {0x0449,"vjoyd"},
    {0x044a,"mmdevldr"},
    {0x0480,"VNetSup"},
    {0x0481,"VREDIR"},
    {0x0483,"VSHARE"},
    {0x0487,"NWLINK"},
    {0x0488,"VTDI"},
    {0x0489,"VIP"},
    {0x048a,"MSTCP"},
    {0x048b,"VCACHE"},
    {0x048e,"NWREDIR"},
    {0x0491,"FILESEC"},
    {0x0492,"NWSERVER"},
    {0x0493,"MSSP"},
    {0x0494,"NSCL"},
    {0x0495,"AFVXD"},
    {0x0496,"NDIS2SUP"},
    {0x0498,"Splitter"},
    {0x0499,"PPPMAC"},
    {0x049a,"VDHCP"},
    {0x049b,"VNBT"},
    {0x049d,"LOGGER"},
    {0x097c,"PCCARD"},
    {0x30f6,"WSVV"},
    {0x33fc,"ASPIENUM"},
    {0x357e,"DSOUND"},
    {0x39e6,"A3D"},
    {0x3bfd,"CWCPROXY"},
    {0x3c78,"VGARTD"},

};

const struct vxd_service *vxd_ndis_service(uint16_t number)
{ return number < VXD_NDIS_SERVICES ? &ndis_services[number] : 0; }
const char *vxd_ndis_host_export(uint16_t n)
{
    static const char *const fullmac[]={
        "CiukiVxdNdisInitializeWrapper","CiukiVxdNdisTerminateWrapper","CiukiVxdNdisRegisterMac",
        "CiukiVxdNdisDeregisterMac","CiukiVxdNdisRegisterAdapter","CiukiVxdNdisDeregisterAdapter",
        "CiukiVxdNdisCompleteOpenAdapter","CiukiVxdNdisCompleteCloseAdapter","CiukiVxdNdisCompleteSend",
        "CiukiVxdNdisCompleteTransferData","CiukiVxdNdisCompleteReset","CiukiVxdNdisCompleteRequest",
        "CiukiVxdNdisIndicateReceive","CiukiVxdNdisIndicateReceiveComplete","CiukiVxdNdisIndicateStatus",
        "CiukiVxdNdisIndicateStatusComplete","CiukiVxdNdisCompleteQueryStatistics"
    };
    if(n>=0x31 && n<=0x41) return fullmac[n-0x31];
    switch(n) {
    case 0x05:return "CiukiVxdNdisOpenConfiguration";
    case 0x06:return "CiukiVxdNdisReadConfiguration";
    case 0x0a:return "CiukiVxdNdisAllocateMemory";
    case 0x0c:return "CiukiVxdNdisSetTimer";
    case 0x0d:return "CiukiVxdNdisCancelTimer";
    case 0x0e:return "CiukiVxdNdisStallExecution";
    case 0x0f:return "CiukiVxdNdisInitializeInterrupt";
    case 0x10:return "CiukiVxdNdisRemoveInterrupt";
    case 0x11:return "CiukiVxdNdisSynchronizeWithInterrupt";
    case 0x19:return "CiukiVxdNdisReinitializePacket";
    case 0x1b:return "CiukiVxdNdisQueryPacket";
    case 0x21:return "CiukiVxdNdisQueryBuffer";
    case 0x27:return "CiukiVxdNdisGetNextBuffer";
    case 0x29:return "CiukiVxdNdisRegisterProtocol";
    case 0x2a:return "CiukiVxdNdisDeregisterProtocol";
    case 0x2b:return "CiukiVxdNdisOpenAdapter";
    case 0x2c:return "CiukiVxdNdisCloseAdapter";
    case 0x2d:return "CiukiVxdNdisSend";
    case 0x2e:return "CiukiVxdNdisTransferData";
    case 0x2f:return "CiukiVxdNdisReset";
    case 0x30:return "CiukiVxdNdisRequest";
    case 0x42:return "CiukiVxdNdisEqualString";
    case 0x45:return "CiukiVxdNdisWriteErrorLogEntry";
    case 0x46:return "CiukiVxdNdisMapIoSpace";
    case 0x48:return "CiukiVxdNdisAllocateSharedMemory";
    case 0x49:return "CiukiVxdNdisFreeSharedMemory";
    case 0x43:return "CiukiVxdNdisRegisterAdapterShutdownHandler";
    case 0x47:return "CiukiVxdNdisDeregisterAdapterShutdownHandler";
    case 0x22:return "CiukiVxdNdisGetBufferPhysicalAddress";
    case 0x08:return "CiukiVxdNdisReadEisaSlotInformation";
    case 0x09:return "CiukiVxdNdisReadMcaPosInformation";
    case 0x12:return "CiukiVxdNdisOpenFile";
    case 0x4a:return "CiukiVxdNdisAllocateDmaChannel";
    case 0x4e:return "CiukiVxdNdisFreeDmaChannel";
    case 0x4b:return "CiukiVxdNdisSetupDmaTransfer";
    case 0x4c:return "CiukiVxdNdisCompleteDmaTransfer";
    case 0x56:return "CiukiVxdNdisService0056";
    case 0x1e:return "CiukiVxdNdisAllocateBuffer";
    case 0x20:return "CiukiVxdNdisFreeBuffer";
    case 0x23:return "CiukiVxdNdisChainBufferAtFront";
    case 0x24:return "CiukiVxdNdisChainBufferAtBack";
    case 0x25:return "CiukiVxdNdisUnchainBufferAtFront";
    case 0x26:return "CiukiVxdNdisUnchainBufferAtBack";
    case 0x28:return "CiukiVxdNdisCopyFromPacketToPacket";
    case 0x5f:return "CiukiVxdNdisQueryBufferOffset";
    case 0x9b:return "CiukiVxdNdisGetFirstBufferFromPacket";
    default:break;
    }
    const struct vxd_service *s=vxd_ndis_service(n);
    return s && s->kind==VXD_SHARED?s->name:0;
}
const char *vxd_device_name(uint16_t device)
{
    for (size_t i = 0; i < sizeof(devices) / sizeof(devices[0]); i++) if (devices[i].id == device) return devices[i].name;
    return 0;
}

static int fail(const char **why, const char *reason) { if (why) *why = reason; return 0; }
static uint32_t rd32(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static void wr16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void wr32(uint8_t *p, uint32_t v) { wr16(p, (uint16_t)v); wr16(p + 2, (uint16_t)(v >> 16)); }
static uint32_t align(uint32_t v, uint32_t a) { return (v + a - 1u) & ~(a - 1u); }

/* Iterative heap sorts (no recursion, no allocation). */
static void sift64(uint64_t *a, size_t start, size_t end)
{
    size_t root = start;
    while (2 * root + 1 < end) {
        size_t child = 2 * root + 1, swap = root;
        if (a[swap] < a[child]) swap = child;
        if (child + 1 < end && a[swap] < a[child + 1]) swap = child + 1;
        if (swap == root) return;
        uint64_t t = a[root]; a[root] = a[swap]; a[swap] = t; root = swap;
    }
}
static void sort64(uint64_t *a, size_t n)
{
    if (n < 2) return;
    for (size_t s = n / 2; s-- > 0;) sift64(a, s, n);
    for (size_t end = n - 1; end > 0; end--) { uint64_t t = a[0]; a[0] = a[end]; a[end] = t; sift64(a, 0, end); }
}
static void sift32(uint32_t *a, size_t start, size_t end)
{
    size_t root = start;
    while (2 * root + 1 < end) {
        size_t child = 2 * root + 1, swap = root;
        if (a[swap] < a[child]) swap = child;
        if (child + 1 < end && a[swap] < a[child + 1]) swap = child + 1;
        if (swap == root) return;
        uint32_t t = a[root]; a[root] = a[swap]; a[swap] = t; root = swap;
    }
}
static void sort32(uint32_t *a, size_t n)
{
    if (n < 2) return;
    for (size_t s = n / 2; s-- > 0;) sift32(a, s, n);
    for (size_t end = n - 1; end > 0; end--) { uint32_t t = a[0]; a[0] = a[end]; a[end] = t; sift32(a, 0, end); }
}

/* How a link is served. */
enum how { HOW_MISSING, HOW_IMPORT, HOW_GETVER, HOW_RET, HOW_RET4, HOW_TRAP, HOW_REGISTERS };
const char *vxd_register_host_export(uint16_t device,uint16_t service)
{
    if(device==1 && service==3) return "Get_Sys_VM_Handle";
    if(device==1 && service==0x44) return "Get_PM_Int_Vector";
    if(device==3 && service==0x0d) return "VPICD_Convert_IRQ_To_Int";
    if(device==0x97c && service==0) return "PCCARD_Get_Version";
    if(device==0x97c && service==1) return "PCCARD_Card_Services";
    return 0;
}
#define STUBS 4u /* getver, ret, ret4, trap: slots in .vxddata in this order */
struct link {
    uint32_t key;        /* device << 16 | service */
    bool referenced;
    uint8_t how;
    uint16_t import;     /* index in the import list when HOW_IMPORT */
    const char *import_name;
};
struct work {
    const struct vxd_allocator *a;
    struct le_info le;
    uint8_t *image;                /* RVA 0 .. le.image_size */
    uint64_t *fix; uint32_t fixes; /* (dest << 32) | index, sorted by dest */
    uint32_t *fix_target; uint8_t *fix_relative;
    uint32_t *site_rva, *site_word; uint8_t *site_ref; uint32_t sites;
    struct link *link; uint32_t links;
    uint32_t imports, import_name_bytes;
    struct le_ddb ddb;
};
static void *take(struct work *w, uint32_t bytes)
{ return bytes ? w->a->allocate(w->a->context, bytes) : 0; }
static void give(struct work *w, void *p, uint32_t bytes) { if (p) w->a->release(w->a->context, p, bytes); }
static void work_release(struct work *w)
{
    give(w, w->image, w->le.image_size);
    give(w, w->fix, w->le.fixups * 8u); give(w, w->fix_target, w->le.fixups * 4u); give(w, w->fix_relative, w->le.fixups);
    give(w, w->site_rva, w->sites * 4u); give(w, w->site_word, w->sites * 4u); give(w, w->site_ref, w->sites);
    give(w, w->link, w->sites * (uint32_t)sizeof(struct link));
    w->image = 0; w->fix = 0; w->fix_target = 0; w->fix_relative = 0; w->site_rva = w->site_word = 0; w->site_ref = 0; w->link = 0;
}
static int collect(void *ctx, uint32_t rva, enum le_fixup_kind kind, uint32_t target)
{
    struct work *w = ctx;
    if (w->fixes >= w->le.fixups) return 1;
    w->fix_target[w->fixes] = target; w->fix_relative[w->fixes] = kind == LE_FIXUP_RELATIVE32;
    w->fix[w->fixes] = (uint64_t)rva << 32 | w->fixes;
    w->fixes++;
    return 0;
}
/* A fixup destination [d, d+4) overlapping [rva, rva+6). */
static bool fixed(const struct work *w, uint32_t rva)
{
    uint32_t low = rva > 3u ? rva - 3u : 0u;
    size_t lo = 0, hi = w->fixes;
    while (lo < hi) { size_t mid = (lo + hi) / 2; if ((uint32_t)(w->fix[mid] >> 32) < low) lo = mid + 1; else hi = mid; }
    return lo < w->fixes && (uint32_t)(w->fix[lo] >> 32) < rva + 6u;
}
static long site_find(const struct work *w, uint32_t rva)
{
    size_t lo = 0, hi = w->sites;
    while (lo < hi) { size_t mid = (lo + hi) / 2; if (w->site_rva[mid] < rva) lo = mid + 1; else hi = mid; }
    return lo < w->sites && w->site_rva[lo] == rva ? (long)lo : -1;
}
/* All loaded LE objects are BIG (le.c); use the shared 32-bit instruction
 * decoder. A VxDcall is the six-byte INT20/service pair, not a two-byte INT
 * followed by four instructions. Undecodable bytes retain the conservative
 * one-byte sweep; decoded immediates, displacements and ModRM bytes are
 * never treated as another instruction or rewritten as a service link. */
static uint32_t instruction_step(const struct work *w,uint32_t at,uint32_t end)
{
    if(end-at>=6u && w->image[at]==0xcd && w->image[at+1]==0x20 && !fixed(w,at)) return 6u;
    uint32_t length=0;const char *why=0;
    return ndis_instruction_length(w->image+at,end-at,&length,&why) && length?length:1u;
}
/* INT20 links at instruction boundaries; no fixup may write any of the
 * six bytes (a relocated value is never a link). */
static uint32_t sites_scan(struct work *w, bool fill)
{
    uint32_t n = 0;
    for (unsigned i = 0; i < w->le.objects; i++) {
        const struct le_object *o = &w->le.object[i];
        if (!o->loaded || !(o->flags & LE_OBJ_EXEC) || o->span < 6u) continue;
        for (uint32_t at = o->rva; at + 6u <= o->rva + o->span;) {
            if (w->image[at] == 0xcd && w->image[at + 1] == 0x20 && !fixed(w, at)) {
                if (fill) { w->site_rva[n] = at; w->site_word[n] = rd32(w->image + at + 2); }
                n++;
            }
            at+=instruction_step(w,at,o->rva+o->span);
        }
    }
    return n;
}
/* A link site is referenced when it is inline code (no site 6 bytes before
 * or after it: not part of a run of thunks), or when a rel32 call/jump/jcc,
 * or a fixup, targets it (a thunk some code reaches). */
static void sites_reach(struct work *w)
{
    for (uint32_t i = 0; i < w->sites; i++) {
        bool before = i && w->site_rva[i - 1] + 6u == w->site_rva[i];
        bool after = i + 1 < w->sites && w->site_rva[i] + 6u == w->site_rva[i + 1];
        w->site_ref[i] = !before && !after;
    }
    for (unsigned i = 0; i < w->le.objects; i++) {
        const struct le_object *o = &w->le.object[i];
        if (!o->loaded || !(o->flags & LE_OBJ_EXEC) || o->span < 6u) continue;
        for (uint32_t at = o->rva; at + 5u <= o->rva + o->span;) {
            const uint8_t *b = w->image + at;
            const uint32_t length=instruction_step(w,at,o->rva+o->span);
            uint32_t target=0;bool branch=false;
            if (length==5u && (b[0] == 0xe8 || b[0] == 0xe9)) { target = at + 5u + rd32(b + 1);branch=true; }
            else if (length==6u && b[0] == 0x0f && (b[1] & 0xf0) == 0x80) { target = at + 6u + rd32(b + 2);branch=true; }
            if(branch) { long s = site_find(w, target);if (s >= 0) w->site_ref[s] = 1; }
            at+=length;
        }
    }
    for (uint32_t i = 0; i < w->fixes; i++) {
        long s = site_find(w, w->fix_target[i]);
        if (s >= 0) w->site_ref[s] = 1;
    }
}
static uint32_t key_of(uint32_t word) { return (word & 0xffff0000u) | (word & 0x7fffu); }
static long link_find(const struct work *w, uint32_t key)
{
    size_t lo = 0, hi = w->links;
    while (lo < hi) { size_t mid = (lo + hi) / 2; if (w->link[mid].key < key) lo = mid + 1; else hi = mid; }
    return lo < w->links && w->link[lo].key == key ? (long)lo : -1;
}
static void missing(struct vxd_census *c, uint16_t device, uint16_t service, const char *name, const char *reason)
{
    if (c->missing < VXD_MISSING_MAX) c->first[c->missing] = (struct vxd_missing){ device, service, name, reason };
    c->missing++;
}
/* Distinct links, how each is served, the census. */
static int links_resolve(struct work *w, vxd_served served, void *ctx, struct vxd_census *c)
{
    if (!w->sites) return 1;
    uint32_t *keys = take(w, w->sites * 4u);
    if (!keys) return 0;
    for (uint32_t i = 0; i < w->sites; i++) keys[i] = key_of(w->site_word[i]);
    sort32(keys, w->sites);
    for (uint32_t i = 0; i < w->sites; i++)
        if (!i || keys[i] != keys[i - 1]) w->link[w->links++] = (struct link){ .key = keys[i] };
    give(w, keys, w->sites * 4u);
    for (uint32_t i = 0; i < w->sites; i++) {
        long l = link_find(w, key_of(w->site_word[i]));
        if (l >= 0 && w->site_ref[i]) w->link[l].referenced = true;
    }
    c->links = w->links;
    for (uint32_t i = 0; i < w->links; i++) {
        struct link *k = &w->link[i];
        uint16_t device = (uint16_t)(k->key >> 16), number = (uint16_t)k->key;
        const struct vxd_service *s = device == VXD_DEVICE_NDIS ? vxd_ndis_service(number) : 0;
        const char *host_name=device==VXD_DEVICE_NDIS?vxd_ndis_host_export(number):0;
        const char *reason = 0;
        if (device != VXD_DEVICE_NDIS) {
            const char *name=vxd_register_host_export(device,number);
            if(name && served && served(ctx,"CIUKIVXD",name)) k->how=HOW_REGISTERS;
            else reason = "vxd-device-not-provided";
        }
        else if (!s) reason = "vxd-ndis-unknown-service";
        else if (s->kind == VXD_REGISTER) k->how = HOW_GETVER;
        else if (s->kind == VXD_TRIVIAL) k->how = s->number == 0x4f ? HOW_RET4 : HOW_RET;
        else if (host_name && (k->referenced || number<0x31 || number>0x41) && served && served(ctx, "NDIS.SYS", host_name)) {
            k->how = HOW_IMPORT; k->import = (uint16_t)w->imports++;
            k->import_name=host_name;
            w->import_name_bytes += align(2u + (uint32_t)strlen(host_name) + 1u, 2u);
        } else reason = s->mac ? "vxd-ndis-mac-interface" : s->kind == VXD_SHARED ? "vxd-ndis-not-implemented" : "vxd-ndis-vxd-abi";
        if (k->referenced) c->referenced++;
        if (device == VXD_DEVICE_NDIS && number == 0x33 && k->referenced) c->ndis_mac = true;
        if (!reason) { if (k->referenced) { if (k->how == HOW_IMPORT || k->how==HOW_REGISTERS) c->imported++; else c->in_image++; } continue; }
        if (k->referenced) missing(c, device, number, s ? s->name : 0, reason);
        else { k->how = HOW_TRAP; c->trapped++; }
    }
    return 1;
}
/* Parse, load at the preferred base, find and resolve the links. */
static int build(struct work *w, const void *file, uint32_t bytes, vxd_served served, void *ctx,
                 struct vxd_census *c, const char **why)
{
    memset(c, 0, sizeof(*c));
    if (!le_parse(&w->le, file, bytes, 0x1000u, why)) return 0;
    memcpy(c->module, w->le.module, sizeof(c->module));
    c->ddk_version = w->le.ddk_version;
    c->dynamic = (w->le.module_flags & 0x38000u) == LE_MODULE_DYNAMIC_VXD;
    w->image = take(w, w->le.image_size);
    w->fix = take(w, w->le.fixups * 8u); w->fix_target = take(w, w->le.fixups * 4u); w->fix_relative = take(w, w->le.fixups);
    if (!w->image || (w->le.fixups && (!w->fix || !w->fix_target || !w->fix_relative))) return fail(why, "vxd-memory");
    if (!le_load(&w->le, w->image, w->le.image_size, VXD_PREFERRED_BASE, collect, w, why)) return 0;
    if (w->fixes != w->le.fixups) return fail(why, "vxd-fixup-count");
    sort64(w->fix, w->fixes);
    if (!le_ddb(&w->le, w->image, VXD_PREFERRED_BASE, &w->ddb, why)) return 0;
    memcpy(c->ddb_name, w->ddb.name, sizeof(c->ddb_name));
    uint32_t n = sites_scan(w, false);
    if (n) {
        w->site_rva = take(w, n * 4u); w->site_word = take(w, n * 4u); w->site_ref = take(w, n);
        w->link = take(w, n * (uint32_t)sizeof(struct link));
        w->sites = n;
        if (!w->site_rva || !w->site_word || !w->site_ref || !w->link) return fail(why, "vxd-memory");
        (void)sites_scan(w, true);
        sites_reach(w);
    }
    c->sites = n;
    if (!links_resolve(w, served, ctx, c)) return fail(why, "vxd-memory");
    return 1;
}
int vxd_check(const void *file, uint32_t bytes, vxd_served served, void *ctx, const struct vxd_allocator *a,
              struct vxd_census *c, const char **why)
{
    if (!a || !a->allocate || !a->release || !c) return fail(why, "vxd-arguments");
    struct work w; memset(&w, 0, sizeof(w)); w.a = a;
    int ok = build(&w, file, bytes, served, ctx, c, why);
    work_release(&w);
    return ok;
}

/* ---- the PE32 image ---- */
#define PE_AT 0x40u
#define MARK_AT 0x20u          /* "CIUKIVXD", entry RVA, exit RVA in the DOS header's reserved words */
static const uint8_t mark[8] = { 'C', 'I', 'U', 'K', 'I', 'V', 'X', 'D' };
/* Stub page offsets. */
#define STUB_ENTRY 0x00u
#define STUB_EXIT 0x50u
#define STUB_GETVER 0x90u
#define STUB_RET 0xa0u
#define STUB_RET4 0xa8u
#define STUB_TRAP 0xb0u
/* Data page offsets. */
#define DATA_SLOTS 0x100u      /* the four stub slots */
#define DATA_IMPORTS 0x120u    /* import descriptors (one module and the terminator) */

static void section(uint8_t *h, const char *name, uint32_t rva, uint32_t span, uint32_t flags)
{
    memset(h, 0, 40);
    for (unsigned i = 0; i < 8 && name[i]; i++) h[i] = (uint8_t)name[i];
    wr32(h + 8, span); wr32(h + 12, rva); wr32(h + 16, span); wr32(h + 20, rva); wr32(h + 36, flags);
}
static uint8_t *emit(uint8_t *p, const uint8_t *bytes, unsigned n) { memcpy(p, bytes, n); return p + n; }
/* The DriverEntry routine: Sys_Dynamic_Device_Init to Control_Proc. Without
 * a provider, EBX/EBP are zero. The native loader seeds both immediates only
 * from a real leased System VM, before relocation and code sealing.
 * CF clear -> STATUS_SUCCESS, set -> STATUS_UNSUCCESSFUL.
 * DriverObject->DriverUnload (DRIVER_OBJECT + 34h) := the exit routine. */
static void stub_entry(uint8_t *p, uint32_t rva, uint32_t control, uint32_t exit_va, uint32_t *reloc)
{
    uint8_t *s = p;
    p = emit(p, (const uint8_t[]){ 0x55, 0x8b, 0xec, 0x53, 0x56, 0x57, 0x8b, 0x45, 0x08, 0x85, 0xc0, 0x74, 0x07, 0xc7, 0x40, 0x34 }, 16);
    *reloc = rva + (uint32_t)(p - s); wr32(p, exit_va); p += 4;
    p = emit(p, (const uint8_t[]){ 0xb8, VXD_SYS_DYNAMIC_DEVICE_INIT, 0, 0, 0, 0xbb }, 6);
    wr32(p, 0); p += 4;
    *p++=0xbd;wr32(p,0);p+=4;
    p = emit(p, (const uint8_t[]){ 0x33, 0xd2, 0x33, 0xf6, 0x33, 0xff, 0xe8 }, 7);
    wr32(p, control - (rva + (uint32_t)(p - s) + 4u)); p += 4;
    emit(p, (const uint8_t[]){ 0xb8, 0, 0, 0, 0, 0x73, 0x05, 0xb8, 0x01, 0, 0, 0xc0, 0x5f, 0x5e, 0x5b, 0x5d, 0xc2, 0x08, 0x00 }, 19);
}
/* The DriverUnload routine: Sys_Dynamic_Device_Exit to Control_Proc. */
static void stub_exit(uint8_t *p, uint32_t rva, uint32_t control)
{
    uint8_t *s = p;
    p = emit(p, (const uint8_t[]){ 0x55, 0x8b, 0xec, 0x53, 0x56, 0x57, 0xb8, VXD_SYS_DYNAMIC_DEVICE_EXIT, 0, 0, 0, 0xbb }, 12);
    wr32(p, 0); p += 4;
    *p++=0xbd;wr32(p,0);p+=4;
    p = emit(p, (const uint8_t[]){ 0x33, 0xd2, 0x33, 0xf6, 0x33, 0xff, 0xe8 }, 7);
    wr32(p, control - (rva + (uint32_t)(p - s) + 4u)); p += 4;
    emit(p, (const uint8_t[]){ 0x5f, 0x5e, 0x5b, 0x5d, 0xc2, 0x04, 0x00 }, 7);
}

int vxd_convert(const void *file, uint32_t bytes, vxd_served served, void *ctx, const struct vxd_allocator *a,
                uint8_t **pe, uint32_t *pe_bytes, struct vxd_census *c, const char **why)
{
    if (!a || !a->allocate || !a->release || !c || !pe || !pe_bytes) return fail(why, "vxd-arguments");
    *pe = 0; *pe_bytes = 0;
    struct work w; memset(&w, 0, sizeof(w)); w.a = a;
    uint32_t *relocs = 0, reloc_cap = 0;
    int ok = 0;
    if (!build(&w, file, bytes, served, ctx, c, why)) goto done;
    /* A static VxD requires the actual critical/device/init-complete boot
     * phases and System VM creation, not the dynamic loader's1B message. */
    if (!c->dynamic) { fail(why, "vxd-static-boot-provider-required"); goto done; }
    if (c->missing) { fail(why, "vxd-links-not-provided"); goto done; }
    /* Layout: headers, the LE objects (RVA 1000h on), one stub page, the
     * data page(s) (stub slots, NDIS.SYS imports), .reloc. */
    const uint32_t stub = w.le.image_size, data = stub + 0x1000u;
    const uint32_t ilt = DATA_IMPORTS + 40u, iat = ilt + (w.imports + 1u) * 4u, names = iat + (w.imports + 1u) * 4u;
    const uint32_t module = names + w.import_name_bytes, data_end = align(module + 9u, 4u);
    const uint32_t data_span = align(data_end, 0x1000u), reloc_rva = data + data_span;
    uint32_t absolute = 0;
    for (uint32_t i = 0; i < w.fixes; i++) if (!w.fix_relative[i]) absolute++;
    reloc_cap = absolute + w.sites + 3u + STUBS;
    relocs = take(&w, reloc_cap * 4u);
    if (!relocs) { fail(why, "vxd-memory"); goto done; }
    uint32_t r = 0;
    for (uint32_t i = 0; i < w.fixes; i++) if (!w.fix_relative[(uint32_t)w.fix[i]]) relocs[r++] = (uint32_t)(w.fix[i] >> 32);
    for (uint32_t i = 0; i < w.sites; i++) {
        long l=link_find(&w,key_of(w.site_word[i]));
        if(w.link[l].how!=HOW_REGISTERS) relocs[r++] = w.site_rva[i] + 2u;
    }
    uint32_t entry_reloc;
    /* The stub routines go into the image later; their relocations now. */
    relocs[r++] = stub + STUB_ENTRY + 16u;
    for (unsigned i = 0; i < STUBS; i++) relocs[r++] = data + DATA_SLOTS + 4u * i;
    sort32(relocs, r);
    /* LE page fixup lists can name the same cross-page operand twice.
     * le_load writes its final absolute value, whereas applying a PE
     * HIGHLOW entry twice would add the image delta twice. Emit one
     * relocation per operand; distinct overlapping operands cannot form
     * a valid PE relocation list. */
    uint32_t unique=0;
    for(uint32_t i=0;i<r;i++) {
        if(unique && relocs[i]==relocs[unique-1]) continue;
        if(unique && relocs[i]-relocs[unique-1]<4u) { fail(why,"vxd-overlapping-relocations");goto done; }
        relocs[unique++]=relocs[i];
    }
    r=unique;
    /* .reloc: one block per 4 KiB page, entries padded to a doubleword. */
    uint32_t reloc_bytes = 0;
    for (uint32_t i = 0; i < r;) {
        uint32_t page = relocs[i] & ~4095u, n = 0;
        while (i < r && (relocs[i] & ~4095u) == page) { i++; n++; }
        reloc_bytes += 8u + 2u * (n + (n & 1u));
    }
    const uint32_t reloc_span = align(reloc_bytes, 0x1000u), size = reloc_rva + reloc_span;
    uint8_t *out = a->allocate(a->context, size);
    if (!out) { fail(why, "vxd-memory"); goto done; }
    memset(out, 0, size);
    memcpy(out + 0x1000u, w.image + 0x1000u, w.le.image_size - 0x1000u);
    /* Stub routines and the in-image services (byte for byte NDIS.VXD's). */
    uint8_t *s = out + stub;
    memset(s, 0x90, 0x1000u);  /* NOP between the routines: a linear sweep stays aligned */
    stub_entry(s + STUB_ENTRY, stub + STUB_ENTRY, w.ddb.control_rva, VXD_PREFERRED_BASE + stub + STUB_EXIT,&entry_reloc);
    stub_exit(s + STUB_EXIT, stub + STUB_EXIT, w.ddb.control_rva);
    if (entry_reloc != stub + STUB_ENTRY + 16u) {
        a->release(a->context, out, size); fail(why, "vxd-stub-layout"); goto done;
    }
    emit(s + STUB_GETVER, (const uint8_t[]){ 0x0d, 0x00, 0x05, 0x00, 0x00, 0xf8, 0xc3 }, 7);
    s[STUB_RET] = 0xc3;
    emit(s + STUB_RET4, (const uint8_t[]){ 0xc2, 0x04, 0x00 }, 3);
    emit(s + STUB_TRAP, (const uint8_t[]){ 0x0f, 0x0b }, 2);  /* UD2: an invalid VxD dynamic link, contained */
    uint8_t *d = out + data;
    wr32(d + DATA_SLOTS + 0, VXD_PREFERRED_BASE + stub + STUB_GETVER);
    wr32(d + DATA_SLOTS + 4, VXD_PREFERRED_BASE + stub + STUB_RET);
    wr32(d + DATA_SLOTS + 8, VXD_PREFERRED_BASE + stub + STUB_RET4);
    wr32(d + DATA_SLOTS + 12, VXD_PREFERRED_BASE + stub + STUB_TRAP);
    /* Imports: one descriptor for NDIS.SYS; lookup and address tables of
     * hint/name RVAs (bound by the host's loader). */
    if (w.imports) {
        uint8_t *desc = d + DATA_IMPORTS;
        wr32(desc + 0, data + ilt); wr32(desc + 12, data + module); wr32(desc + 16, data + iat);
        uint32_t at = names;
        for (uint32_t i = 0; i < w.links; i++) {
            const struct link *k = &w.link[i];
            if (k->how != HOW_IMPORT) continue;
            const char *name = k->import_name;
            uint32_t len = (uint32_t)strlen(name);
            wr32(d + ilt + 4u * k->import, data + at); wr32(d + iat + 4u * k->import, data + at);
            memcpy(d + at + 2u, name, len);
            at += align(2u + len + 1u, 2u);
        }
        memcpy(d + module, "NDIS.SYS", 9);
    }
    /* Each link site becomes the indirect call or jump VMM patches in. */
    for (uint32_t i = 0; i < w.sites; i++) {
        long l = link_find(&w, key_of(w.site_word[i]));
        const struct link *k = &w.link[l];
        if(k->how==HOW_REGISTERS) continue; /* graph trap preserves the register ABI */
        uint32_t slot = k->how == HOW_IMPORT ? data + iat + 4u * k->import :
                        data + DATA_SLOTS + 4u * (k->how == HOW_GETVER ? 0u : k->how == HOW_RET ? 1u : k->how == HOW_RET4 ? 2u : 3u);
        uint8_t *b = out + w.site_rva[i];
        b[0] = 0xff; b[1] = (w.site_word[i] & 0x8000u) ? 0x25 : 0x15;
        wr32(b + 2, VXD_PREFERRED_BASE + slot);
    }
    /* .reloc blocks. */
    uint8_t *rb = out + reloc_rva;
    for (uint32_t i = 0; i < r;) {
        uint32_t page = relocs[i] & ~4095u, n = 0, first = i;
        while (i < r && (relocs[i] & ~4095u) == page) { i++; n++; }
        uint32_t block = 8u + 2u * (n + (n & 1u));
        wr32(rb, page); wr32(rb + 4, block);
        for (uint32_t k = 0; k < n; k++) wr16(rb + 8 + 2 * k, (uint16_t)(0x3000u | (relocs[first + k] & 4095u)));
        rb += block;
    }
    /* Headers. */
    out[0] = 'M'; out[1] = 'Z'; wr32(out + 0x3c, PE_AT);
    memcpy(out + MARK_AT, mark, 8); wr32(out + MARK_AT + 8, stub + STUB_ENTRY); wr32(out + MARK_AT + 12, stub + STUB_EXIT);
    uint8_t *h = out + PE_AT;
    memcpy(h, "PE\0\0", 4);
    unsigned loaded = 0;
    for (unsigned i = 0; i < w.le.objects; i++) loaded += w.le.object[i].loaded;
    const unsigned count = loaded + 3u;
    wr16(h + 4, 0x014c); wr16(h + 6, (uint16_t)count); wr16(h + 20, 0xe0); wr16(h + 22, 0x0102);
    uint8_t *o = h + 24;
    wr16(o, 0x010b);
    uint32_t code = 0x1000u;
    for (unsigned i = 0; i < w.le.objects; i++) if (w.le.object[i].loaded && (w.le.object[i].flags & LE_OBJ_EXEC)) code += w.le.object[i].span;
    wr32(o + 4, code); wr32(o + 8, size - 0x1000u - code);
    wr32(o + 16, stub + STUB_ENTRY); wr32(o + 20, 0x1000u); wr32(o + 24, data);
    wr32(o + 28, VXD_PREFERRED_BASE); wr32(o + 32, 0x1000u); wr32(o + 36, 0x200u);
    wr16(o + 40, 4); wr16(o + 48, 4);
    wr32(o + 56, size); wr32(o + 60, 0x1000u); wr16(o + 68, 1);
    wr32(o + 72, 0x40000u); wr32(o + 76, 0x1000u); wr32(o + 80, 0x100000u); wr32(o + 84, 0x1000u);
    wr32(o + 92, 16);
    if (w.imports) { wr32(o + 96 + 8 * 1, data + DATA_IMPORTS); wr32(o + 96 + 8 * 1 + 4, 40); wr32(o + 96 + 8 * 12, data + iat); wr32(o + 96 + 8 * 12 + 4, (w.imports + 1u) * 4u); }
    wr32(o + 96 + 8 * 5, reloc_rva); wr32(o + 96 + 8 * 5 + 4, reloc_bytes);
    uint8_t *t = o + 0xe0;
    for (unsigned i = 0; i < w.le.objects; i++) {
        const struct le_object *ob = &w.le.object[i];
        if (!ob->loaded) continue;
        char name[8] = { '.', 'l', 'e', (char)('0' + (i + 1) / 10), (char)('0' + (i + 1) % 10), 0, 0, 0 };
        /* VMM maps every VxD object writable at ring 0 (VxDs keep data in
         * their code objects): code objects are written through the host's
         * mediated writes. */
        uint32_t flags = 0x40000000u | 0x80000000u |
                         ((ob->flags & LE_OBJ_EXEC) ? 0x20000020u : 0x00000040u) |
                         ((ob->flags & LE_OBJ_DISCARD) ? 0x02000000u : 0u);
        section(t, name, ob->rva, ob->span, flags); t += 40;
    }
    section(t, ".vxdstub", stub, 0x1000u, 0x60000020u); t += 40;
    section(t, ".vxddata", data, data_span, 0xc0000040u); t += 40;
    section(t, ".reloc", reloc_rva, reloc_span, 0x40000040u);
    *pe = out; *pe_bytes = size; ok = 1;
done:
    give(&w, relocs, reloc_cap * 4u);
    work_release(&w);
    return ok;
}
void vxd_release(const struct vxd_allocator *a, uint8_t *pe, uint32_t pe_bytes)
{ if (a && pe) a->release(a->context, pe, pe_bytes); }
int vxd_routines(const uint8_t *pe, uint32_t pe_bytes, uint32_t *entry_rva, uint32_t *exit_rva)
{
    if (!pe || pe_bytes < 0x1000u || memcmp(pe + MARK_AT, mark, 8)) return 0;
    uint32_t e = rd32(pe + MARK_AT + 8), x = rd32(pe + MARK_AT + 12);
    if (!e || !x || e >= pe_bytes || x >= pe_bytes) return 0;
    if (entry_rva) *entry_rva = e;
    if (exit_rva) *exit_rva = x;
    return 1;
}
int vxd_client_context(uint8_t *pe,uint32_t bytes,uint32_t handle,uint32_t client)
{
    uint32_t entry,exit;
    if(handle<0x10000 || handle>=0xc0000000u || client<0x10000 || client>=0xc0000000u ||
       !vxd_routines(pe,bytes,&entry,&exit) || bytes-entry<65u || bytes-exit<37u ||
       pe[entry+25]!=0xbb || pe[entry+30]!=0xbd || pe[exit+11]!=0xbb || pe[exit+16]!=0xbd) return 0;
    wr32(pe+entry+26,handle);wr32(pe+entry+31,client);
    wr32(pe+exit+12,handle);wr32(pe+exit+17,client);return 1;
}
