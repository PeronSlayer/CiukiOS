/* f2-01: literal contract oracle for target-generated ABI data.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ciuki/abi.h>
#include "../../src/kernel/drivers/video/voodoo/voodoo_wire.h"
_Static_assert(CM_VOODOO_LFB_ACCESS == 0x63u, "private individual LFB command");
_Static_assert(CM_VOODOO_LFB_LOAD == 0u, "private LFB load operation");
_Static_assert(CM_VOODOO_LFB_STORE == 1u, "private LFB store operation");
_Static_assert(sizeof(struct cm_voodoo_lfb_access) == 16u, "private LFB access size");
_Static_assert(__builtin_offsetof(struct cm_voodoo_lfb_access, offset) == 0u, "private LFB byte offset");
_Static_assert(__builtin_offsetof(struct cm_voodoo_lfb_access, bytes) == 4u, "private LFB access width");
_Static_assert(__builtin_offsetof(struct cm_voodoo_lfb_access, operation) == 8u, "private LFB operation");
_Static_assert(__builtin_offsetof(struct cm_voodoo_lfb_access, value) == 12u, "private LFB value/reply");
_Static_assert(CM_VOODOO_LFB_TRAP == 0x64u, "private trapped LFB range command");
_Static_assert(CM_VOODOO_LFB_CHECK == 0x65u, "private trapped LFB retirement check (fx-tdfxfin Part 13, no record)");
_Static_assert(CM_VOODOO_LFB_TRAP_BYTES == 0x400000u, "trapped LFB range: the 4 MiB aperture");
_Static_assert(sizeof(struct cm_voodoo_lfb_trap) == 12u, "trapped LFB range record size");
_Static_assert(__builtin_offsetof(struct cm_voodoo_lfb_trap, address) == 0u, "trapped range user address");
_Static_assert(__builtin_offsetof(struct cm_voodoo_lfb_trap, bytes) == 4u, "trapped range bytes");
_Static_assert(__builtin_offsetof(struct cm_voodoo_lfb_trap, enable) == 8u, "trapped range enable");
_Static_assert(CM_VOODOO_GAMMA_VALUE == 0x5du, "private original gamma command");
_Static_assert(CM_VOODOO_GAMMA_SCALAR == 0u, "private original scalar gamma");
_Static_assert(CM_VOODOO_GAMMA_RGB == 1u, "private original RGB gamma");
_Static_assert(sizeof(struct cm_voodoo_gamma_value) == 140u, "private gamma record size");
_Static_assert(__builtin_offsetof(struct cm_voodoo_gamma_value, kind) == 0u, "gamma entry kind");
_Static_assert(__builtin_offsetof(struct cm_voodoo_gamma_value, value_bits) == 4u, "gamma binary64 values");
_Static_assert(sizeof(((struct cm_voodoo_gamma_value *)0)->value_bits) == 24u, "three binary64 gamma values");
_Static_assert(__builtin_offsetof(struct cm_voodoo_gamma_value, setting_bytes) == 28u, "gamma setting lengths");
_Static_assert(__builtin_offsetof(struct cm_voodoo_gamma_value, table) == 44u, "gamma loaded table reply");
_Static_assert(__builtin_offsetof(struct cm_voodoo_gamma_value, settings) == 140u, "gamma copied settings");
_Static_assert(CIUKI_SYS_BLOCK_JOB == 108u, "block job syscall");
_Static_assert(CIUKI_BLOCK_JOB_VERSION == 1u, "block job VERSION");
_Static_assert(CIUKI_BLOCK_JOB_START == 0u, "block job START");
_Static_assert(CIUKI_BLOCK_JOB_READ == 1u, "block job READ");
_Static_assert(CIUKI_BLOCK_JOB_WRITE == 2u, "block job WRITE");
_Static_assert(CIUKI_BLOCK_JOB_SYNC == 3u, "block job SYNC");
_Static_assert(CIUKI_BLOCK_JOB_PROGRESS == 4u, "block job PROGRESS");
_Static_assert(CIUKI_BLOCK_JOB_DONE == 5u, "block job DONE");
_Static_assert(CIUKI_BLOCK_JOB_QUERY == 0u, "block job QUERY");
_Static_assert(CIUKI_BLOCK_JOB_APPLY == 1u, "block job APPLY");
_Static_assert(CIUKI_BLOCK_JOB_SECTORS == 128u, "block job SECTORS");

#include "../../sdk/pe/pe.h"
/* fx-ndis round 6 adds shared PE functions, no new public record/constant. */
_Static_assert(sizeof(struct pe_section)==20,"shared PE section layout unchanged");
_Static_assert(__builtin_offsetof(struct pe_section,rva)==0,"shared PE section RVA");
_Static_assert(__builtin_offsetof(struct pe_section,span)==4,"shared PE section span");
_Static_assert(__builtin_offsetof(struct pe_section,raw)==8,"shared PE raw size");
_Static_assert(__builtin_offsetof(struct pe_section,offset)==12,"shared PE file offset");
_Static_assert(__builtin_offsetof(struct pe_section,flags)==16,"shared PE section flags");
_Static_assert(_Generic(&pe_store,int (*)(struct pe_image *,uint32_t,const void *,uint32_t):1,default:0),"shared PE store signature");
_Static_assert(_Generic(&pe_page_flags,uint32_t (*)(const struct pe_image *,uint32_t):1,default:0),"shared PE page flags signature");
_Static_assert(_Generic(&pe_discardable_page,int (*)(const struct pe_image *,uint32_t):1,default:0),"shared PE discardable page signature");
_Static_assert(_Generic(&pe_discard,int (*)(struct pe_image *,void *,int (*)(void *,uint32_t)):1,default:0),"shared PE discard signature");
_Static_assert(_Generic(&pe_import_data,int (*)(struct pe_image *,void *,int (*)(void *,uint32_t,uint32_t)):1,default:0),"shared PE import-data signature");
_Static_assert(CIUKI_MIXER_BASS==7u,"hardware bass line");
_Static_assert(CIUKI_MIXER_TREBLE==8u,"hardware treble line");
#include "../../sdk/libzip/ciukizip.h"
#include "../../sdk/private/ndis_store.h" /* private call-99 size/offset assertions on both targets */
#include "../../apps/desktop/protocol.h"
#include "../../apps/libdeskui/emoji.h"
#include "../../apps/libdeskui/deskui.h"
#include "../../apps/libdeskui/v3.h"
_Static_assert(DESK_CREATE_FIRST_PAINT==2u,"initial hidden surface opt-in");
_Static_assert(DESK_CONFIGURE_FIRST_PAINT==4u,"initial hidden native surface acknowledgement");
_Static_assert(sizeof(((struct du_window *)0)->first_paint_safe)==4,"initial paint state width");
_Static_assert(__builtin_offsetof(struct du_window,first_paint_safe)==__builtin_offsetof(struct du_window,old_zoomed)+4,"initial paint state appended");
#if defined(__i386__)
_Static_assert(__builtin_offsetof(struct du_window,first_paint_safe)==10116u,"i686 initial paint state offset");
#endif
/* fx-instmore adds one function, no records or numeric ABI constants. */
_Static_assert(__builtin_types_compatible_p(__typeof__(&du3_notify),
               int (*)(struct du3_connection *, unsigned, uint32_t, uint32_t, const void *, unsigned)),
               "deskui notification signature");
/* fx-u13stfiles: appended cache-only lookup and worker completion API. */
_Static_assert(__builtin_types_compatible_p(__typeof__(&du_file_icon_cached),
               const uint32_t *(*)(const char *, int64_t, unsigned)), "cache-only icon signature");
_Static_assert(__builtin_types_compatible_p(__typeof__(&du_file_icon_warm_wait),
               int (*)(const char *, int64_t, unsigned, int (*)(void *), void *)), "icon completion signature");
#include "../../apps/desktop/settings_catalog.h"   /* fx-sshchk round 5: DESK_SETTINGS_SHELLSTATE */
/* fx-w98func2: appended edit state, independent per control and copied with dialogs. */
_Static_assert(DESK_V3_SYSTEM_MENU==116u,"application-owned task-button system menu opcode");
_Static_assert(__builtin_offsetof(struct du_edit_undo,kind)==0,"edit Undo kind");
_Static_assert(__builtin_offsetof(struct du_edit_undo,cursor)==sizeof(size_t),"edit Undo cursor");
_Static_assert(__builtin_offsetof(struct du_edit_undo,anchor)==2*sizeof(size_t),"edit Undo anchor");
_Static_assert(__builtin_offsetof(struct du_edit_undo,text)==3*sizeof(size_t),"edit Undo text");
_Static_assert(sizeof(struct du_edit_undo)==3*sizeof(size_t)+DU_TEXT_MAX,"edit Undo extent");
_Static_assert(sizeof(((struct du_widget *)0)->hotkey_capture)==4,"hot key capture width");
#if defined(__i386__)
_Static_assert(__builtin_offsetof(struct du_widget,edit_undo)==1584,"appended per-control Undo");
_Static_assert(__builtin_offsetof(struct du_widget,hotkey_capture)==2636,"appended hot key control mode");
#endif
/* fx-explorer: opt-in list options use the widget's existing alignment
 * padding. Existing widget offsets remain unchanged; fx-w98func2 appends
 * edit state and updates the containing i686 UI extents below. */
_Static_assert(DU_TILES==5,"deskui tile view appends to the existing view constants");
/* fx-renameedit: the in-place label editor modes of a DU_EDIT (du_widget.wrap), and the list's edited item
 * (du_widget.tick, index + 1): existing fields, no layout change. */
_Static_assert(DU_EDIT_LABEL==1,"deskui one-line label editor mode");
_Static_assert(DU_EDIT_LABEL_WRAP==2,"deskui wrapped label editor mode");
_Static_assert(sizeof(((struct du_widget *)0)->wrap)==1 && sizeof(((struct du_widget *)0)->tick)==4,"label editor state fits the existing fields");
/* fx-renameedit round 2: du_label_edit_font keeps the label's font, line pitch and text top in a DU_EDIT's lo, line
 * and big (up-down and trackbar fields an edit never uses): no layout change. */
_Static_assert(sizeof(((struct du_widget *)0)->lo)==4 && sizeof(((struct du_widget *)0)->line)==4 &&
               sizeof(((struct du_widget *)0)->big)==4,"label editor font state fits the existing fields");
_Static_assert(DU_LIST_SINGLE_CLICK==1u,"deskui single-click option");
_Static_assert(DU_LIST_SCROLL_COLUMNS==2u,"deskui horizontal column scrolling option");
_Static_assert((DU_LIST_SINGLE_CLICK&DU_LIST_SCROLL_COLUMNS)==0u,"deskui list options are distinct");
_Static_assert(sizeof(((struct du_widget *)0)->list_options)==1,"deskui list options width");
_Static_assert(__builtin_offsetof(struct du_widget,list_options)==__builtin_offsetof(struct du_widget,no_tabstop)+1,"deskui list options follow no_tabstop");
_Static_assert(DU_LIST_SINGLE_CLICK==1u && DU_LIST_SCROLL_COLUMNS==2u && DU_LIST_LABEL_CACHE==4u && (DU_LIST_LABEL_CACHE&0xffu)==DU_LIST_LABEL_CACHE,"filesperf4 label cache option is the third bit of the one-byte list options");
_Static_assert(DU_LIST_OWNER_FIT==8u && (DU_LIST_OWNER_FIT&0xffu)==DU_LIST_OWNER_FIT &&
               (DU_LIST_OWNER_FIT&(DU_LIST_SINGLE_CLICK|DU_LIST_SCROLL_COLUMNS|DU_LIST_LABEL_CACHE))==0u,"fx-bigfolders round 4 owner column fit is the fourth bit of the one-byte list options");
_Static_assert(DU_LIST_FIT_REQUEST==0x4649u,"fx-bigfolders round 4 column fit request event key");
_Static_assert(DU_LIST_POSITIONS_INDEX==16u && (DU_LIST_POSITIONS_INDEX&0xffu)==DU_LIST_POSITIONS_INDEX &&
               (DU_LIST_POSITIONS_INDEX&(DU_LIST_SINGLE_CLICK|DU_LIST_SCROLL_COLUMNS|DU_LIST_LABEL_CACHE|DU_LIST_OWNER_FIT))==0u,"fx-bigfolders round 4 positions index is the fifth bit of the one-byte list options");
_Static_assert(DU_LIST_NO_FOCUS==32u && (DU_LIST_NO_FOCUS&0xffu)==DU_LIST_NO_FOCUS &&
               (DU_LIST_NO_FOCUS&(DU_LIST_SINGLE_CLICK|DU_LIST_SCROLL_COLUMNS|DU_LIST_LABEL_CACHE|DU_LIST_OWNER_FIT|DU_LIST_POSITIONS_INDEX))==0u,"fx-explorerkeys no-focused-item option is the sixth bit of the one-byte list options");
#if defined(__i386__)
_Static_assert(__builtin_offsetof(struct du_widget,list_options)==1531,"deskui i686 list options occupy padding");
#endif
/* fx-explorer round 2: the list view background record (du_widget.data of a
 * DU_LISTVIEW); one pointer then four 32-bit fields on both native widths. */
_Static_assert(__builtin_offsetof(struct du_list_background,pixels)==0,"list background pixels offset");
_Static_assert(__builtin_offsetof(struct du_list_background,width)==sizeof(void *),"list background width offset");
_Static_assert(__builtin_offsetof(struct du_list_background,height)==sizeof(void *)+4,"list background height offset");
_Static_assert(__builtin_offsetof(struct du_list_background,text_set)==sizeof(void *)+8,"list background text_set offset");
_Static_assert(__builtin_offsetof(struct du_list_background,text)==sizeof(void *)+12,"list background text offset");
_Static_assert(sizeof(struct du_list_background)==(sizeof(void *)==4 ? 20 : 24),"list background size");
/* fx-emoji: picker record has no kernel/wire pointers; both native widths. */
_Static_assert(sizeof(struct du_emoji_entry)==8+3*sizeof(void *),"emoji entry size");
_Static_assert(_Alignof(struct du_emoji_entry)==_Alignof(void *),"emoji entry alignment");
_Static_assert(__builtin_offsetof(struct du_emoji_entry,cell)==0,"emoji cell offset");
_Static_assert(__builtin_offsetof(struct du_emoji_entry,category)==4,"emoji category offset");
_Static_assert(__builtin_offsetof(struct du_emoji_entry,sequence)==8,"emoji sequence offset");
_Static_assert(__builtin_offsetof(struct du_emoji_entry,name)==8+sizeof(void *),"emoji name offset");
_Static_assert(__builtin_offsetof(struct du_emoji_entry,keywords)==8+2*sizeof(void *),"emoji keywords offset");
_Static_assert(DESK_V3_DESKTOP==32u,"Web desktop style ABI");
_Static_assert(DESK_V3_STYLES==8388159u,"desktop style mask ABI including system-modal errors and the Win32 FIXED/NOMINBOX/NOMAXBOX caption bits (lead 2026-12-10)");
_Static_assert(DESK_V3_SYSTEM_MODAL==524288u,"retained-lease system-modal error ABI");
_Static_assert((DESK_V3_SYSTEM_MODAL&(DESK_V3_POPUP_BITS|DESK_V3_NOICON|DESK_OWNED_NOACTIVATE|DESK_V3_TIP|DESK_V3_MODAL))==0u,"system-modal bit is independent");
_Static_assert(DESK_V3_BORDER==512u,"fx-bc-w32q round 6 WS_BORDER captionless frame");
_Static_assert(DESK_V3_DLGFRAME==1024u,"fx-bc-w32q round 6 WS_DLGFRAME captionless frame");
_Static_assert(DESK_V3_NOTASK==2048u,"fx-bc-w32q round 6 tool pop-up off the taskbar");
_Static_assert(DESK_V3_FRAME_EXACT==4096u,"exact captionless frame ABI");
_Static_assert(DESK_V3_FRAME_SHIFT==13u,"exact frame width shift ABI");
_Static_assert(DESK_V3_FRAME_MASK==57344u,"exact frame width mask ABI");
_Static_assert(DESK_V3_SIZING==65536u,"independent sizing capability ABI");
_Static_assert(DESK_V3_NOICON==131072u,"caption without system menu ABI");
_Static_assert(DESK_V3_POPUP_BITS==130560u,"captionless popup capabilities ABI");
_Static_assert(DESK_OWNED_NOACTIVATE==64u&&(DESK_OWNED_NOACTIVATE&DESK_V3_STYLES)==0u,"fx-sfix-r7 owned no-activate bit is not a v3 frame bit");
/* fx-followups1: the tooltip bit is no frame bit, is accepted for v3 windows and owned pop-ups, and clears every owned-only bit. */
_Static_assert(DESK_V3_TIP==262144u&&(DESK_V3_STYLES&DESK_V3_TIP)==DESK_V3_TIP&&(DESK_OWNED_STYLES&DESK_V3_TIP)==DESK_V3_TIP,"tooltip fade bit ABI");
_Static_assert((DESK_V3_TIP&(DESK_V3_POPUP_BITS|DESK_V3_NOICON|DESK_OWNED_NOACTIVATE|DESK_V3_DESKTOP|DESK_V3_TOPMOST|DESK_V3_MODAL))==0u,"tooltip fade bit overlaps a frame, owned or window bit");
_Static_assert(CIUKI_NETWORK_ENUM==5u,"WNet includes device-less resources");
/* fx-bc-ax8 round 4: named pipe actions and states (enums are not dumped). */
_Static_assert(CIUKI_NPIPE_CREATE==1&&CIUKI_NPIPE_OPEN==2&&CIUKI_NPIPE_LISTEN==3&&CIUKI_NPIPE_DISCONNECT==4,"npipe actions");
_Static_assert(CIUKI_NPIPE_WAIT==5&&CIUKI_NPIPE_PEEK==6&&CIUKI_NPIPE_INFO==7&&CIUKI_NPIPE_SET_STATE==8,"npipe actions");
_Static_assert(CIUKI_NPIPE_READ==9&&CIUKI_NPIPE_WRITE==10&&CIUKI_NPIPE_CANCEL==11,"npipe actions");
_Static_assert(CIUKI_MAILSLOT_CREATE==1&&CIUKI_MAILSLOT_OPEN==2&&CIUKI_MAILSLOT_READ==3&&CIUKI_MAILSLOT_WRITE==4,"mailslot actions");
_Static_assert(CIUKI_MAILSLOT_INFO==5&&CIUKI_MAILSLOT_SET_TIMEOUT==6&&CIUKI_MAILSLOT_CANCEL==7,"mailslot actions");
_Static_assert(CIUKI_NPIPE_LISTENING==1&&CIUKI_NPIPE_CONNECTED==2&&CIUKI_NPIPE_CLOSING==3&&CIUKI_NPIPE_DISCONNECTED==4,"npipe states");

/* fx-bc-w16ui: independent packed Windows 3.1 record oracle. */
#include "../../sdk/win16/ui/records.h"
/* Round 3: independent Windows 3.1 multimedia field offsets. */
_Static_assert(sizeof(struct w16_wavehdr)==32,"w16_wavehdr size");
_Static_assert(_Alignof(struct w16_wavehdr)==1,"w16_wavehdr alignment");
_Static_assert(__builtin_offsetof(struct w16_wavehdr,data)==0,"w16_wavehdr.data");
_Static_assert(__builtin_offsetof(struct w16_wavehdr,bytes)==4,"w16_wavehdr.bytes");
_Static_assert(__builtin_offsetof(struct w16_wavehdr,recorded)==8,"w16_wavehdr.recorded");
_Static_assert(__builtin_offsetof(struct w16_wavehdr,user)==12,"w16_wavehdr.user");
_Static_assert(__builtin_offsetof(struct w16_wavehdr,flags)==16,"w16_wavehdr.flags");
_Static_assert(__builtin_offsetof(struct w16_wavehdr,loops)==20,"w16_wavehdr.loops");
_Static_assert(__builtin_offsetof(struct w16_wavehdr,next)==24,"w16_wavehdr.next");
_Static_assert(__builtin_offsetof(struct w16_wavehdr,reserved)==28,"w16_wavehdr.reserved");
_Static_assert(sizeof(struct w16_midihdr)==28,"w16_midihdr size");
_Static_assert(_Alignof(struct w16_midihdr)==1,"w16_midihdr alignment");
_Static_assert(__builtin_offsetof(struct w16_midihdr,data)==0,"w16_midihdr.data");
_Static_assert(__builtin_offsetof(struct w16_midihdr,bytes)==4,"w16_midihdr.bytes");
_Static_assert(__builtin_offsetof(struct w16_midihdr,recorded)==8,"w16_midihdr.recorded");
_Static_assert(__builtin_offsetof(struct w16_midihdr,user)==12,"w16_midihdr.user");
_Static_assert(__builtin_offsetof(struct w16_midihdr,flags)==16,"w16_midihdr.flags");
_Static_assert(__builtin_offsetof(struct w16_midihdr,next)==20,"w16_midihdr.next");
_Static_assert(__builtin_offsetof(struct w16_midihdr,reserved)==24,"w16_midihdr.reserved");
_Static_assert(sizeof(struct w16_mmtime)==8,"w16_mmtime size");
_Static_assert(_Alignof(struct w16_mmtime)==1,"w16_mmtime alignment");
_Static_assert(__builtin_offsetof(struct w16_mmtime,type)==0,"w16_mmtime.type");
_Static_assert(__builtin_offsetof(struct w16_mmtime,value)==2,"w16_mmtime.value");
_Static_assert(sizeof(struct w16_printdlg)==52,"w16_printdlg size");
_Static_assert(_Alignof(struct w16_printdlg)==1,"w16_printdlg alignment");
_Static_assert(__builtin_offsetof(struct w16_printdlg,size)==0,"w16_printdlg.size");
_Static_assert(__builtin_offsetof(struct w16_printdlg,owner)==4,"w16_printdlg.owner");
_Static_assert(__builtin_offsetof(struct w16_printdlg,devmode)==6,"w16_printdlg.devmode");
_Static_assert(__builtin_offsetof(struct w16_printdlg,devnames)==8,"w16_printdlg.devnames");
_Static_assert(__builtin_offsetof(struct w16_printdlg,dc)==10,"w16_printdlg.dc");
_Static_assert(__builtin_offsetof(struct w16_printdlg,flags)==12,"w16_printdlg.flags");
_Static_assert(__builtin_offsetof(struct w16_printdlg,from_page)==16,"w16_printdlg.from_page");
_Static_assert(__builtin_offsetof(struct w16_printdlg,to_page)==18,"w16_printdlg.to_page");
_Static_assert(__builtin_offsetof(struct w16_printdlg,minimum_page)==20,"w16_printdlg.minimum_page");
_Static_assert(__builtin_offsetof(struct w16_printdlg,maximum_page)==22,"w16_printdlg.maximum_page");
_Static_assert(__builtin_offsetof(struct w16_printdlg,copies)==24,"w16_printdlg.copies");
_Static_assert(__builtin_offsetof(struct w16_printdlg,instance)==26,"w16_printdlg.instance");
_Static_assert(__builtin_offsetof(struct w16_printdlg,custom_data)==28,"w16_printdlg.custom_data");
_Static_assert(__builtin_offsetof(struct w16_printdlg,print_hook)==32,"w16_printdlg.print_hook");
_Static_assert(__builtin_offsetof(struct w16_printdlg,setup_hook)==36,"w16_printdlg.setup_hook");
_Static_assert(__builtin_offsetof(struct w16_printdlg,print_name)==40,"w16_printdlg.print_name");
_Static_assert(__builtin_offsetof(struct w16_printdlg,setup_name)==44,"w16_printdlg.setup_name");
_Static_assert(__builtin_offsetof(struct w16_printdlg,print_template)==48,"w16_printdlg.print_template");
_Static_assert(__builtin_offsetof(struct w16_printdlg,setup_template)==50,"w16_printdlg.setup_template");
_Static_assert(sizeof(struct w16_findreplace)==36,"w16_findreplace size");
_Static_assert(_Alignof(struct w16_findreplace)==1,"w16_findreplace alignment");
_Static_assert(__builtin_offsetof(struct w16_findreplace,size)==0,"w16_findreplace.size");
_Static_assert(__builtin_offsetof(struct w16_findreplace,owner)==4,"w16_findreplace.owner");
_Static_assert(__builtin_offsetof(struct w16_findreplace,instance)==6,"w16_findreplace.instance");
_Static_assert(__builtin_offsetof(struct w16_findreplace,flags)==8,"w16_findreplace.flags");
_Static_assert(__builtin_offsetof(struct w16_findreplace,find)==12,"w16_findreplace.find");
_Static_assert(__builtin_offsetof(struct w16_findreplace,replace)==16,"w16_findreplace.replace");
_Static_assert(__builtin_offsetof(struct w16_findreplace,find_capacity)==20,"w16_findreplace.find_capacity");
_Static_assert(__builtin_offsetof(struct w16_findreplace,replace_capacity)==22,"w16_findreplace.replace_capacity");
_Static_assert(__builtin_offsetof(struct w16_findreplace,custom_data)==24,"w16_findreplace.custom_data");
_Static_assert(__builtin_offsetof(struct w16_findreplace,hook)==28,"w16_findreplace.hook");
_Static_assert(__builtin_offsetof(struct w16_findreplace,template_name)==32,"w16_findreplace.template_name");
_Static_assert(sizeof(struct w16_localinfo)==6,"w16_localinfo size");
_Static_assert(_Alignof(struct w16_localinfo)==1,"w16_localinfo alignment");
_Static_assert(__builtin_offsetof(struct w16_localinfo,size)==0,"w16_localinfo.size");
_Static_assert(__builtin_offsetof(struct w16_localinfo,items)==4,"w16_localinfo.items");
_Static_assert(sizeof(struct w16_localentry)==22,"w16_localentry size");
_Static_assert(_Alignof(struct w16_localentry)==1,"w16_localentry alignment");
_Static_assert(__builtin_offsetof(struct w16_localentry,size)==0,"w16_localentry.size");
_Static_assert(__builtin_offsetof(struct w16_localentry,handle)==4,"w16_localentry.handle");
_Static_assert(__builtin_offsetof(struct w16_localentry,address)==6,"w16_localentry.address");
_Static_assert(__builtin_offsetof(struct w16_localentry,bytes)==8,"w16_localentry.bytes");
_Static_assert(__builtin_offsetof(struct w16_localentry,flags)==10,"w16_localentry.flags");
_Static_assert(__builtin_offsetof(struct w16_localentry,locks)==12,"w16_localentry.locks");
_Static_assert(__builtin_offsetof(struct w16_localentry,type)==14,"w16_localentry.type");
_Static_assert(__builtin_offsetof(struct w16_localentry,heap)==16,"w16_localentry.heap");
_Static_assert(__builtin_offsetof(struct w16_localentry,heap_type)==18,"w16_localentry.heap_type");
_Static_assert(__builtin_offsetof(struct w16_localentry,next)==20,"w16_localentry.next");
/* Next round packed media records, independent byte oracle. */
_Static_assert(sizeof(struct w16_mmioinfo)==66,"w16_mmioinfo size");
_Static_assert(_Alignof(struct w16_mmioinfo)==1,"w16_mmioinfo packed");
_Static_assert(__builtin_offsetof(struct w16_mmioinfo,flags)==0,"w16_mmioinfo.flags");
_Static_assert(__builtin_offsetof(struct w16_mmioinfo,fourcc)==4,"w16_mmioinfo.fourcc");
_Static_assert(__builtin_offsetof(struct w16_mmioinfo,procedure)==8,"w16_mmioinfo.procedure");
_Static_assert(__builtin_offsetof(struct w16_mmioinfo,error)==12,"w16_mmioinfo.error");
_Static_assert(__builtin_offsetof(struct w16_mmioinfo,task)==14,"w16_mmioinfo.task");
_Static_assert(__builtin_offsetof(struct w16_mmioinfo,buffer_bytes)==16,"w16_mmioinfo.buffer_bytes");
_Static_assert(__builtin_offsetof(struct w16_mmioinfo,buffer)==20,"w16_mmioinfo.buffer");
_Static_assert(__builtin_offsetof(struct w16_mmioinfo,next)==24,"w16_mmioinfo.next");
_Static_assert(__builtin_offsetof(struct w16_mmioinfo,read_end)==28,"w16_mmioinfo.read_end");
_Static_assert(__builtin_offsetof(struct w16_mmioinfo,write_end)==32,"w16_mmioinfo.write_end");
_Static_assert(__builtin_offsetof(struct w16_mmioinfo,buffer_offset)==36,"w16_mmioinfo.buffer_offset");
_Static_assert(__builtin_offsetof(struct w16_mmioinfo,disk_offset)==40,"w16_mmioinfo.disk_offset");
_Static_assert(__builtin_offsetof(struct w16_mmioinfo,info)==44,"w16_mmioinfo.info");
_Static_assert(__builtin_offsetof(struct w16_mmioinfo,reserved1)==56,"w16_mmioinfo.reserved1");
_Static_assert(__builtin_offsetof(struct w16_mmioinfo,reserved2)==60,"w16_mmioinfo.reserved2");
_Static_assert(__builtin_offsetof(struct w16_mmioinfo,handle)==64,"w16_mmioinfo.handle");
_Static_assert(sizeof(struct w16_mci_open)==20,"w16_mci_open size");
_Static_assert(_Alignof(struct w16_mci_open)==1,"w16_mci_open packed");
_Static_assert(__builtin_offsetof(struct w16_mci_open,callback)==0,"w16_mci_open.callback");
_Static_assert(__builtin_offsetof(struct w16_mci_open,device)==4,"w16_mci_open.device");
_Static_assert(__builtin_offsetof(struct w16_mci_open,reserved)==6,"w16_mci_open.reserved");
_Static_assert(__builtin_offsetof(struct w16_mci_open,type)==8,"w16_mci_open.type");
_Static_assert(__builtin_offsetof(struct w16_mci_open,element)==12,"w16_mci_open.element");
_Static_assert(__builtin_offsetof(struct w16_mci_open,alias)==16,"w16_mci_open.alias");
/* Round 2 Win16 literal ABI oracle. */
_Static_assert(sizeof(struct w16_logfont)==50,"w16_logfont size");
_Static_assert(_Alignof(struct w16_logfont)==1,"w16_logfont packed alignment");
_Static_assert(__builtin_offsetof(struct w16_logfont,height)==0,"w16_logfont.height");
_Static_assert(__builtin_offsetof(struct w16_logfont,width)==2,"w16_logfont.width");
_Static_assert(__builtin_offsetof(struct w16_logfont,escapement)==4,"w16_logfont.escapement");
_Static_assert(__builtin_offsetof(struct w16_logfont,orientation)==6,"w16_logfont.orientation");
_Static_assert(__builtin_offsetof(struct w16_logfont,weight)==8,"w16_logfont.weight");
_Static_assert(__builtin_offsetof(struct w16_logfont,italic)==10,"w16_logfont.italic");
_Static_assert(__builtin_offsetof(struct w16_logfont,underline)==11,"w16_logfont.underline");
_Static_assert(__builtin_offsetof(struct w16_logfont,strikeout)==12,"w16_logfont.strikeout");
_Static_assert(__builtin_offsetof(struct w16_logfont,charset)==13,"w16_logfont.charset");
_Static_assert(__builtin_offsetof(struct w16_logfont,out_precision)==14,"w16_logfont.out_precision");
_Static_assert(__builtin_offsetof(struct w16_logfont,clip_precision)==15,"w16_logfont.clip_precision");
_Static_assert(__builtin_offsetof(struct w16_logfont,quality)==16,"w16_logfont.quality");
_Static_assert(__builtin_offsetof(struct w16_logfont,pitch)==17,"w16_logfont.pitch");
_Static_assert(__builtin_offsetof(struct w16_logfont,face)==18,"w16_logfont.face");
_Static_assert(sizeof(struct w16_textmetric)==31,"w16_textmetric size");
_Static_assert(_Alignof(struct w16_textmetric)==1,"w16_textmetric packed alignment");
_Static_assert(__builtin_offsetof(struct w16_textmetric,height)==0,"w16_textmetric.height");
_Static_assert(__builtin_offsetof(struct w16_textmetric,ascent)==2,"w16_textmetric.ascent");
_Static_assert(__builtin_offsetof(struct w16_textmetric,descent)==4,"w16_textmetric.descent");
_Static_assert(__builtin_offsetof(struct w16_textmetric,internal_leading)==6,"w16_textmetric.internal_leading");
_Static_assert(__builtin_offsetof(struct w16_textmetric,external_leading)==8,"w16_textmetric.external_leading");
_Static_assert(__builtin_offsetof(struct w16_textmetric,average_width)==10,"w16_textmetric.average_width");
_Static_assert(__builtin_offsetof(struct w16_textmetric,maximum_width)==12,"w16_textmetric.maximum_width");
_Static_assert(__builtin_offsetof(struct w16_textmetric,weight)==14,"w16_textmetric.weight");
_Static_assert(__builtin_offsetof(struct w16_textmetric,italic)==16,"w16_textmetric.italic");
_Static_assert(__builtin_offsetof(struct w16_textmetric,underline)==17,"w16_textmetric.underline");
_Static_assert(__builtin_offsetof(struct w16_textmetric,strikeout)==18,"w16_textmetric.strikeout");
_Static_assert(__builtin_offsetof(struct w16_textmetric,first_char)==19,"w16_textmetric.first_char");
_Static_assert(__builtin_offsetof(struct w16_textmetric,last_char)==20,"w16_textmetric.last_char");
_Static_assert(__builtin_offsetof(struct w16_textmetric,default_char)==21,"w16_textmetric.default_char");
_Static_assert(__builtin_offsetof(struct w16_textmetric,break_char)==22,"w16_textmetric.break_char");
_Static_assert(__builtin_offsetof(struct w16_textmetric,pitch)==23,"w16_textmetric.pitch");
_Static_assert(__builtin_offsetof(struct w16_textmetric,charset)==24,"w16_textmetric.charset");
_Static_assert(__builtin_offsetof(struct w16_textmetric,overhang)==25,"w16_textmetric.overhang");
_Static_assert(__builtin_offsetof(struct w16_textmetric,aspect_x)==27,"w16_textmetric.aspect_x");
_Static_assert(__builtin_offsetof(struct w16_textmetric,aspect_y)==29,"w16_textmetric.aspect_y");
_Static_assert(sizeof(struct w16_bitmap)==14,"w16_bitmap size");
_Static_assert(_Alignof(struct w16_bitmap)==1,"w16_bitmap packed alignment");
_Static_assert(__builtin_offsetof(struct w16_bitmap,type)==0,"w16_bitmap.type");
_Static_assert(__builtin_offsetof(struct w16_bitmap,width)==2,"w16_bitmap.width");
_Static_assert(__builtin_offsetof(struct w16_bitmap,height)==4,"w16_bitmap.height");
_Static_assert(__builtin_offsetof(struct w16_bitmap,stride)==6,"w16_bitmap.stride");
_Static_assert(__builtin_offsetof(struct w16_bitmap,planes)==8,"w16_bitmap.planes");
_Static_assert(__builtin_offsetof(struct w16_bitmap,bits_per_pixel)==9,"w16_bitmap.bits_per_pixel");
_Static_assert(__builtin_offsetof(struct w16_bitmap,bits)==10,"w16_bitmap.bits");
_Static_assert(sizeof(struct w16_logpen)==10,"w16_logpen size");
_Static_assert(_Alignof(struct w16_logpen)==1,"w16_logpen packed alignment");
_Static_assert(__builtin_offsetof(struct w16_logpen,style)==0,"w16_logpen.style");
_Static_assert(__builtin_offsetof(struct w16_logpen,width_x)==2,"w16_logpen.width_x");
_Static_assert(__builtin_offsetof(struct w16_logpen,width_y)==4,"w16_logpen.width_y");
_Static_assert(__builtin_offsetof(struct w16_logpen,color)==6,"w16_logpen.color");
_Static_assert(sizeof(struct w16_logbrush)==8,"w16_logbrush size");
_Static_assert(_Alignof(struct w16_logbrush)==1,"w16_logbrush packed alignment");
_Static_assert(__builtin_offsetof(struct w16_logbrush,style)==0,"w16_logbrush.style");
_Static_assert(__builtin_offsetof(struct w16_logbrush,color)==2,"w16_logbrush.color");
_Static_assert(__builtin_offsetof(struct w16_logbrush,hatch)==6,"w16_logbrush.hatch");
_Static_assert(sizeof(struct w16_openfilename)==72,"w16_openfilename size");
_Static_assert(_Alignof(struct w16_openfilename)==1,"w16_openfilename packed alignment");
_Static_assert(__builtin_offsetof(struct w16_openfilename,size)==0,"w16_openfilename.size");
_Static_assert(__builtin_offsetof(struct w16_openfilename,owner)==4,"w16_openfilename.owner");
_Static_assert(__builtin_offsetof(struct w16_openfilename,instance)==6,"w16_openfilename.instance");
_Static_assert(__builtin_offsetof(struct w16_openfilename,filter)==8,"w16_openfilename.filter");
_Static_assert(__builtin_offsetof(struct w16_openfilename,custom_filter)==12,"w16_openfilename.custom_filter");
_Static_assert(__builtin_offsetof(struct w16_openfilename,custom_capacity)==16,"w16_openfilename.custom_capacity");
_Static_assert(__builtin_offsetof(struct w16_openfilename,filter_index)==20,"w16_openfilename.filter_index");
_Static_assert(__builtin_offsetof(struct w16_openfilename,file)==24,"w16_openfilename.file");
_Static_assert(__builtin_offsetof(struct w16_openfilename,file_capacity)==28,"w16_openfilename.file_capacity");
_Static_assert(__builtin_offsetof(struct w16_openfilename,file_title)==32,"w16_openfilename.file_title");
_Static_assert(__builtin_offsetof(struct w16_openfilename,title_capacity)==36,"w16_openfilename.title_capacity");
_Static_assert(__builtin_offsetof(struct w16_openfilename,initial_directory)==40,"w16_openfilename.initial_directory");
_Static_assert(__builtin_offsetof(struct w16_openfilename,title)==44,"w16_openfilename.title");
_Static_assert(__builtin_offsetof(struct w16_openfilename,flags)==48,"w16_openfilename.flags");
_Static_assert(__builtin_offsetof(struct w16_openfilename,file_offset)==52,"w16_openfilename.file_offset");
_Static_assert(__builtin_offsetof(struct w16_openfilename,extension_offset)==54,"w16_openfilename.extension_offset");
_Static_assert(__builtin_offsetof(struct w16_openfilename,default_extension)==56,"w16_openfilename.default_extension");
_Static_assert(__builtin_offsetof(struct w16_openfilename,custom_data)==60,"w16_openfilename.custom_data");
_Static_assert(__builtin_offsetof(struct w16_openfilename,hook)==64,"w16_openfilename.hook");
_Static_assert(__builtin_offsetof(struct w16_openfilename,template_name)==68,"w16_openfilename.template_name");
_Static_assert(sizeof(struct w16_choosecolor)==32,"w16_choosecolor size");
_Static_assert(_Alignof(struct w16_choosecolor)==1,"w16_choosecolor packed alignment");
_Static_assert(__builtin_offsetof(struct w16_choosecolor,size)==0,"w16_choosecolor.size");
_Static_assert(__builtin_offsetof(struct w16_choosecolor,owner)==4,"w16_choosecolor.owner");
_Static_assert(__builtin_offsetof(struct w16_choosecolor,instance)==6,"w16_choosecolor.instance");
_Static_assert(__builtin_offsetof(struct w16_choosecolor,color)==8,"w16_choosecolor.color");
_Static_assert(__builtin_offsetof(struct w16_choosecolor,custom_colors)==12,"w16_choosecolor.custom_colors");
_Static_assert(__builtin_offsetof(struct w16_choosecolor,flags)==16,"w16_choosecolor.flags");
_Static_assert(__builtin_offsetof(struct w16_choosecolor,custom_data)==20,"w16_choosecolor.custom_data");
_Static_assert(__builtin_offsetof(struct w16_choosecolor,hook)==24,"w16_choosecolor.hook");
_Static_assert(__builtin_offsetof(struct w16_choosecolor,template_name)==28,"w16_choosecolor.template_name");
_Static_assert(sizeof(struct w16_choosefont)==46,"w16_choosefont size");
_Static_assert(_Alignof(struct w16_choosefont)==1,"w16_choosefont packed alignment");
_Static_assert(__builtin_offsetof(struct w16_choosefont,size)==0,"w16_choosefont.size");
_Static_assert(__builtin_offsetof(struct w16_choosefont,owner)==4,"w16_choosefont.owner");
_Static_assert(__builtin_offsetof(struct w16_choosefont,dc)==6,"w16_choosefont.dc");
_Static_assert(__builtin_offsetof(struct w16_choosefont,font)==8,"w16_choosefont.font");
_Static_assert(__builtin_offsetof(struct w16_choosefont,point_size)==12,"w16_choosefont.point_size");
_Static_assert(__builtin_offsetof(struct w16_choosefont,flags)==14,"w16_choosefont.flags");
_Static_assert(__builtin_offsetof(struct w16_choosefont,color)==18,"w16_choosefont.color");
_Static_assert(__builtin_offsetof(struct w16_choosefont,custom_data)==22,"w16_choosefont.custom_data");
_Static_assert(__builtin_offsetof(struct w16_choosefont,hook)==26,"w16_choosefont.hook");
_Static_assert(__builtin_offsetof(struct w16_choosefont,template_name)==30,"w16_choosefont.template_name");
_Static_assert(__builtin_offsetof(struct w16_choosefont,instance)==34,"w16_choosefont.instance");
_Static_assert(__builtin_offsetof(struct w16_choosefont,style)==36,"w16_choosefont.style");
_Static_assert(__builtin_offsetof(struct w16_choosefont,font_type)==40,"w16_choosefont.font_type");
_Static_assert(__builtin_offsetof(struct w16_choosefont,minimum_size)==42,"w16_choosefont.minimum_size");
_Static_assert(__builtin_offsetof(struct w16_choosefont,maximum_size)==44,"w16_choosefont.maximum_size");
_Static_assert(sizeof(struct w16_moduleentry)==276,"w16_moduleentry size");
_Static_assert(_Alignof(struct w16_moduleentry)==1,"w16_moduleentry packed alignment");
_Static_assert(__builtin_offsetof(struct w16_moduleentry,size)==0,"w16_moduleentry.size");
_Static_assert(__builtin_offsetof(struct w16_moduleentry,name)==4,"w16_moduleentry.name");
_Static_assert(__builtin_offsetof(struct w16_moduleentry,module)==14,"w16_moduleentry.module");
_Static_assert(__builtin_offsetof(struct w16_moduleentry,usage)==16,"w16_moduleentry.usage");
_Static_assert(__builtin_offsetof(struct w16_moduleentry,path)==18,"w16_moduleentry.path");
_Static_assert(__builtin_offsetof(struct w16_moduleentry,next)==274,"w16_moduleentry.next");
_Static_assert(sizeof(struct w16_taskentry)==40,"w16_taskentry size");
_Static_assert(_Alignof(struct w16_taskentry)==1,"w16_taskentry packed alignment");
_Static_assert(__builtin_offsetof(struct w16_taskentry,size)==0,"w16_taskentry.size");
_Static_assert(__builtin_offsetof(struct w16_taskentry,task)==4,"w16_taskentry.task");
_Static_assert(__builtin_offsetof(struct w16_taskentry,parent)==6,"w16_taskentry.parent");
_Static_assert(__builtin_offsetof(struct w16_taskentry,instance)==8,"w16_taskentry.instance");
_Static_assert(__builtin_offsetof(struct w16_taskentry,module)==10,"w16_taskentry.module");
_Static_assert(__builtin_offsetof(struct w16_taskentry,ss)==12,"w16_taskentry.ss");
_Static_assert(__builtin_offsetof(struct w16_taskentry,sp)==14,"w16_taskentry.sp");
_Static_assert(__builtin_offsetof(struct w16_taskentry,stack_top)==16,"w16_taskentry.stack_top");
_Static_assert(__builtin_offsetof(struct w16_taskentry,stack_minimum)==18,"w16_taskentry.stack_minimum");
_Static_assert(__builtin_offsetof(struct w16_taskentry,stack_bottom)==20,"w16_taskentry.stack_bottom");
_Static_assert(__builtin_offsetof(struct w16_taskentry,events)==22,"w16_taskentry.events");
_Static_assert(__builtin_offsetof(struct w16_taskentry,queue)==24,"w16_taskentry.queue");
_Static_assert(__builtin_offsetof(struct w16_taskentry,name)==26,"w16_taskentry.name");
_Static_assert(__builtin_offsetof(struct w16_taskentry,psp_offset)==36,"w16_taskentry.psp_offset");
_Static_assert(__builtin_offsetof(struct w16_taskentry,next)==38,"w16_taskentry.next");
_Static_assert(sizeof(struct w16_globalentry)==36,"w16_globalentry size");
_Static_assert(_Alignof(struct w16_globalentry)==1,"w16_globalentry packed alignment");
_Static_assert(__builtin_offsetof(struct w16_globalentry,size)==0,"w16_globalentry.size");
_Static_assert(__builtin_offsetof(struct w16_globalentry,address)==4,"w16_globalentry.address");
_Static_assert(__builtin_offsetof(struct w16_globalentry,bytes)==8,"w16_globalentry.bytes");
_Static_assert(__builtin_offsetof(struct w16_globalentry,block)==12,"w16_globalentry.block");
_Static_assert(__builtin_offsetof(struct w16_globalentry,locks)==14,"w16_globalentry.locks");
_Static_assert(__builtin_offsetof(struct w16_globalentry,page_locks)==16,"w16_globalentry.page_locks");
_Static_assert(__builtin_offsetof(struct w16_globalentry,flags)==18,"w16_globalentry.flags");
_Static_assert(__builtin_offsetof(struct w16_globalentry,heap)==20,"w16_globalentry.heap");
_Static_assert(__builtin_offsetof(struct w16_globalentry,owner)==22,"w16_globalentry.owner");
_Static_assert(__builtin_offsetof(struct w16_globalentry,type)==24,"w16_globalentry.type");
_Static_assert(__builtin_offsetof(struct w16_globalentry,data)==26,"w16_globalentry.data");
_Static_assert(__builtin_offsetof(struct w16_globalentry,next)==28,"w16_globalentry.next");
_Static_assert(__builtin_offsetof(struct w16_globalentry,next_alt)==32,"w16_globalentry.next_alt");
_Static_assert(sizeof(struct w16_globalinfo)==10,"w16_globalinfo size");
_Static_assert(_Alignof(struct w16_globalinfo)==1,"w16_globalinfo packed alignment");
_Static_assert(__builtin_offsetof(struct w16_globalinfo,size)==0,"w16_globalinfo.size");
_Static_assert(__builtin_offsetof(struct w16_globalinfo,items)==4,"w16_globalinfo.items");
_Static_assert(__builtin_offsetof(struct w16_globalinfo,free_items)==6,"w16_globalinfo.free_items");
_Static_assert(__builtin_offsetof(struct w16_globalinfo,lru_items)==8,"w16_globalinfo.lru_items");
/* End round 2 Win16 oracle. */
_Static_assert(sizeof(struct w16_point)==4,"w16_point size");
_Static_assert(_Alignof(struct w16_point)==1,"w16_point packed alignment");
_Static_assert(__builtin_offsetof(struct w16_point,x)==0,"w16_point.x");
_Static_assert(__builtin_offsetof(struct w16_point,y)==2,"w16_point.y");
_Static_assert(sizeof(struct w16_rect)==8,"w16_rect size");
_Static_assert(_Alignof(struct w16_rect)==1,"w16_rect packed alignment");
_Static_assert(__builtin_offsetof(struct w16_rect,left)==0,"w16_rect.left");
_Static_assert(__builtin_offsetof(struct w16_rect,top)==2,"w16_rect.top");
_Static_assert(__builtin_offsetof(struct w16_rect,right)==4,"w16_rect.right");
_Static_assert(__builtin_offsetof(struct w16_rect,bottom)==6,"w16_rect.bottom");
_Static_assert(sizeof(struct w16_msg)==18,"w16_msg size");
_Static_assert(_Alignof(struct w16_msg)==1,"w16_msg packed alignment");
_Static_assert(__builtin_offsetof(struct w16_msg,hwnd)==0,"w16_msg.hwnd");
_Static_assert(__builtin_offsetof(struct w16_msg,message)==2,"w16_msg.message");
_Static_assert(__builtin_offsetof(struct w16_msg,wparam)==4,"w16_msg.wparam");
_Static_assert(__builtin_offsetof(struct w16_msg,lparam)==6,"w16_msg.lparam");
_Static_assert(__builtin_offsetof(struct w16_msg,time)==10,"w16_msg.time");
_Static_assert(__builtin_offsetof(struct w16_msg,point)==14,"w16_msg.point");
_Static_assert(sizeof(struct w16_wndclass)==26,"w16_wndclass size");
_Static_assert(_Alignof(struct w16_wndclass)==1,"w16_wndclass packed alignment");
_Static_assert(__builtin_offsetof(struct w16_wndclass,style)==0,"w16_wndclass.style");
_Static_assert(__builtin_offsetof(struct w16_wndclass,procedure)==2,"w16_wndclass.procedure");
_Static_assert(__builtin_offsetof(struct w16_wndclass,class_extra)==6,"w16_wndclass.class_extra");
_Static_assert(__builtin_offsetof(struct w16_wndclass,window_extra)==8,"w16_wndclass.window_extra");
_Static_assert(__builtin_offsetof(struct w16_wndclass,instance)==10,"w16_wndclass.instance");
_Static_assert(__builtin_offsetof(struct w16_wndclass,icon)==12,"w16_wndclass.icon");
_Static_assert(__builtin_offsetof(struct w16_wndclass,cursor)==14,"w16_wndclass.cursor");
_Static_assert(__builtin_offsetof(struct w16_wndclass,background)==16,"w16_wndclass.background");
_Static_assert(__builtin_offsetof(struct w16_wndclass,menu_name)==18,"w16_wndclass.menu_name");
_Static_assert(__builtin_offsetof(struct w16_wndclass,class_name)==22,"w16_wndclass.class_name");
_Static_assert(sizeof(struct w16_create)==34,"w16_create size");
_Static_assert(_Alignof(struct w16_create)==1,"w16_create packed alignment");
_Static_assert(__builtin_offsetof(struct w16_create,parameter)==0,"w16_create.parameter");
_Static_assert(__builtin_offsetof(struct w16_create,instance)==4,"w16_create.instance");
_Static_assert(__builtin_offsetof(struct w16_create,menu)==6,"w16_create.menu");
_Static_assert(__builtin_offsetof(struct w16_create,parent)==8,"w16_create.parent");
_Static_assert(__builtin_offsetof(struct w16_create,cy)==10,"w16_create.cy");
_Static_assert(__builtin_offsetof(struct w16_create,cx)==12,"w16_create.cx");
_Static_assert(__builtin_offsetof(struct w16_create,y)==14,"w16_create.y");
_Static_assert(__builtin_offsetof(struct w16_create,x)==16,"w16_create.x");
_Static_assert(__builtin_offsetof(struct w16_create,style)==18,"w16_create.style");
_Static_assert(__builtin_offsetof(struct w16_create,name)==22,"w16_create.name");
_Static_assert(__builtin_offsetof(struct w16_create,class_name)==26,"w16_create.class_name");
_Static_assert(__builtin_offsetof(struct w16_create,extended_style)==30,"w16_create.extended_style");
_Static_assert(sizeof(struct w16_paint)==32,"w16_paint size");
_Static_assert(_Alignof(struct w16_paint)==1,"w16_paint packed alignment");
_Static_assert(__builtin_offsetof(struct w16_paint,dc)==0,"w16_paint.dc");
_Static_assert(__builtin_offsetof(struct w16_paint,erase)==2,"w16_paint.erase");
_Static_assert(__builtin_offsetof(struct w16_paint,rect)==4,"w16_paint.rect");
_Static_assert(__builtin_offsetof(struct w16_paint,restore)==12,"w16_paint.restore");
_Static_assert(__builtin_offsetof(struct w16_paint,incremental)==14,"w16_paint.incremental");
_Static_assert(__builtin_offsetof(struct w16_paint,reserved)==16,"w16_paint.reserved");
_Static_assert(sizeof(struct w16_windowpos)==14,"w16_windowpos size");
_Static_assert(_Alignof(struct w16_windowpos)==1,"w16_windowpos packed alignment");
_Static_assert(__builtin_offsetof(struct w16_windowpos,hwnd)==0,"w16_windowpos.hwnd");
_Static_assert(__builtin_offsetof(struct w16_windowpos,after)==2,"w16_windowpos.after");
_Static_assert(__builtin_offsetof(struct w16_windowpos,x)==4,"w16_windowpos.x");
_Static_assert(__builtin_offsetof(struct w16_windowpos,y)==6,"w16_windowpos.y");
_Static_assert(__builtin_offsetof(struct w16_windowpos,cx)==8,"w16_windowpos.cx");
_Static_assert(__builtin_offsetof(struct w16_windowpos,cy)==10,"w16_windowpos.cy");
_Static_assert(__builtin_offsetof(struct w16_windowpos,flags)==12,"w16_windowpos.flags");
_Static_assert(sizeof(struct w16_drawitem)==26,"w16_drawitem size");
_Static_assert(_Alignof(struct w16_drawitem)==1,"w16_drawitem packed alignment");
_Static_assert(__builtin_offsetof(struct w16_drawitem,type)==0,"w16_drawitem.type");
_Static_assert(__builtin_offsetof(struct w16_drawitem,control)==2,"w16_drawitem.control");
_Static_assert(__builtin_offsetof(struct w16_drawitem,item)==4,"w16_drawitem.item");
_Static_assert(__builtin_offsetof(struct w16_drawitem,action)==6,"w16_drawitem.action");
_Static_assert(__builtin_offsetof(struct w16_drawitem,state)==8,"w16_drawitem.state");
_Static_assert(__builtin_offsetof(struct w16_drawitem,hwnd)==10,"w16_drawitem.hwnd");
_Static_assert(__builtin_offsetof(struct w16_drawitem,dc)==12,"w16_drawitem.dc");
_Static_assert(__builtin_offsetof(struct w16_drawitem,rect)==14,"w16_drawitem.rect");
_Static_assert(__builtin_offsetof(struct w16_drawitem,data)==22,"w16_drawitem.data");
_Static_assert(sizeof(struct w16_measureitem)==14,"w16_measureitem size");
_Static_assert(_Alignof(struct w16_measureitem)==1,"w16_measureitem packed alignment");
_Static_assert(__builtin_offsetof(struct w16_measureitem,type)==0,"w16_measureitem.type");
_Static_assert(__builtin_offsetof(struct w16_measureitem,control)==2,"w16_measureitem.control");
_Static_assert(__builtin_offsetof(struct w16_measureitem,item)==4,"w16_measureitem.item");
_Static_assert(__builtin_offsetof(struct w16_measureitem,width)==6,"w16_measureitem.width");
_Static_assert(__builtin_offsetof(struct w16_measureitem,height)==8,"w16_measureitem.height");
_Static_assert(__builtin_offsetof(struct w16_measureitem,data)==10,"w16_measureitem.data");
_Static_assert(sizeof(struct w16_deleteitem)==12,"w16_deleteitem size");
_Static_assert(_Alignof(struct w16_deleteitem)==1,"w16_deleteitem packed alignment");
_Static_assert(__builtin_offsetof(struct w16_deleteitem,type)==0,"w16_deleteitem.type");
_Static_assert(__builtin_offsetof(struct w16_deleteitem,control)==2,"w16_deleteitem.control");
_Static_assert(__builtin_offsetof(struct w16_deleteitem,item)==4,"w16_deleteitem.item");
_Static_assert(__builtin_offsetof(struct w16_deleteitem,hwnd)==6,"w16_deleteitem.hwnd");
_Static_assert(__builtin_offsetof(struct w16_deleteitem,data)==8,"w16_deleteitem.data");
_Static_assert(sizeof(struct w16_compareitem)==18,"w16_compareitem size");
_Static_assert(_Alignof(struct w16_compareitem)==1,"w16_compareitem packed alignment");
_Static_assert(__builtin_offsetof(struct w16_compareitem,type)==0,"w16_compareitem.type");
_Static_assert(__builtin_offsetof(struct w16_compareitem,control)==2,"w16_compareitem.control");
_Static_assert(__builtin_offsetof(struct w16_compareitem,hwnd)==4,"w16_compareitem.hwnd");
_Static_assert(__builtin_offsetof(struct w16_compareitem,item1)==6,"w16_compareitem.item1");
_Static_assert(__builtin_offsetof(struct w16_compareitem,data1)==8,"w16_compareitem.data1");
_Static_assert(__builtin_offsetof(struct w16_compareitem,item2)==12,"w16_compareitem.item2");
_Static_assert(__builtin_offsetof(struct w16_compareitem,data2)==14,"w16_compareitem.data2");
_Static_assert(sizeof(struct w16_copydata)==12,"w16_copydata size");
_Static_assert(_Alignof(struct w16_copydata)==1,"w16_copydata packed alignment");
_Static_assert(__builtin_offsetof(struct w16_copydata,tag)==0,"w16_copydata.tag");
_Static_assert(__builtin_offsetof(struct w16_copydata,bytes)==4,"w16_copydata.bytes");
_Static_assert(__builtin_offsetof(struct w16_copydata,data)==8,"w16_copydata.data");
_Static_assert(sizeof(struct w16_nccalc)==28,"w16_nccalc size");
_Static_assert(_Alignof(struct w16_nccalc)==1,"w16_nccalc packed alignment");
_Static_assert(__builtin_offsetof(struct w16_nccalc,rects)==0,"w16_nccalc.rects");
_Static_assert(__builtin_offsetof(struct w16_nccalc,position)==24,"w16_nccalc.position");
_Static_assert(sizeof(struct w16_mdicreate)==26,"w16_mdicreate size");
_Static_assert(_Alignof(struct w16_mdicreate)==1,"w16_mdicreate packed alignment");
_Static_assert(__builtin_offsetof(struct w16_mdicreate,class_name)==0,"w16_mdicreate.class_name");
_Static_assert(__builtin_offsetof(struct w16_mdicreate,title)==4,"w16_mdicreate.title");
_Static_assert(__builtin_offsetof(struct w16_mdicreate,owner)==8,"w16_mdicreate.owner");
_Static_assert(__builtin_offsetof(struct w16_mdicreate,x)==10,"w16_mdicreate.x");
_Static_assert(__builtin_offsetof(struct w16_mdicreate,y)==12,"w16_mdicreate.y");
_Static_assert(__builtin_offsetof(struct w16_mdicreate,cx)==14,"w16_mdicreate.cx");
_Static_assert(__builtin_offsetof(struct w16_mdicreate,cy)==16,"w16_mdicreate.cy");
_Static_assert(__builtin_offsetof(struct w16_mdicreate,style)==18,"w16_mdicreate.style");
_Static_assert(__builtin_offsetof(struct w16_mdicreate,parameter)==22,"w16_mdicreate.parameter");
_Static_assert(sizeof(((struct w16_paint *)0)->reserved)==16,"Win16 paint reserved extent");

#include "../../sdk/libdisk/include/libdisk.h"
_Static_assert(sizeof(struct disk_volume)==20,"libdisk disk_volume ABI");
_Static_assert(__builtin_offsetof(struct disk_volume,unmounted)==3,"libdisk unmounted offset");
#include "../../sdk/sysroot-overlay/include/ciuki/font.h"
/* fx-fontviews: additive libfont metadata; no kernel/wire layout changes. */
_Static_assert(sizeof(struct ciuki_font_classification)==16,"font classification size");
_Static_assert(_Alignof(struct ciuki_font_classification)==2,"font classification alignment");
_Static_assert(__builtin_offsetof(struct ciuki_font_classification,panose)==0,"font classification.panose");
_Static_assert(sizeof(((struct ciuki_font_classification *)0)->panose)==10,"font classification panose extent");
_Static_assert(__builtin_offsetof(struct ciuki_font_classification,family_class)==10,"font classification.family_class");
_Static_assert(__builtin_offsetof(struct ciuki_font_classification,weight)==12,"font classification.weight");
_Static_assert(__builtin_offsetof(struct ciuki_font_classification,selection)==14,"font classification.selection");
/* fx-nsresponsive round 2: 512 cached glyph bitmaps per face (was 128: four
 * subpixel phases of one size of Latin text did not fit); the byte cap of
 * the cache is unchanged. */
_Static_assert(CIUKI_FONT_CACHE_GLYPHS==512u,"libfont glyph cache entries per face");
_Static_assert(CIUKI_FONT_CACHE_BYTES==256u*1024u,"libfont glyph cache byte cap per face");
#include "../../sdk/win32/include/w32/server.h"
_Static_assert(W32R_CALLER == 4u, "fx-q3resp caller attribution packet kind");
_Static_assert(W32R_PACKET_INLINE == 2u, "fx-w32first inline-reply packet version");
_Static_assert(W32R_PROCESS_OWNER == 26u, "Recycle Bin process identity RPC");
_Static_assert(W32R_PRINT_NOTIFY == 27u, "print worker notification RPC");
/* fx-xf5: RegLoadKey/RegUnLoadKey/RegSaveKey/RegReplaceKey request (next free number after 27). */
_Static_assert(W32R_HIVE == 28u, "fx-xf5 hive RPC");
/* fx-pointprint c19: AddPrinterConnection/AddPrinterDriver(Ex) relay (next free number after 28; the 0x100.. groups and the private 0x1c0/0x1d0 are untouched). */
_Static_assert(W32R_PRINT_CONNECT == 29u, "fx-pointprint winspool relay RPC");
_Static_assert(W32R_PC_CONNECT == 1u && W32R_PC_DRIVER == 2u && W32R_PC_STATUS == 3u, "winspool relay client actions");
_Static_assert(W32R_PC_CANCEL == 4u && W32R_PC_TAKE == 5u && W32R_PC_DONE == 6u, "winspool relay cancel and desktop actions");
_Static_assert(W32R_PC_POLL == 7u, "winspool relay: the desktop asks whether a taken request's caller still waits");
_Static_assert(W32R_PC_QUEUED == 1u && W32R_PC_LAUNCHED == 2u && W32R_PC_FINISHED == 3u, "winspool relay request states");
_Static_assert(W32R_PC_EX == 1u && W32R_PC_MAX == 8u && W32R_PC_PER_CLIENT == 2u, "winspool relay driver flag and bounds");
_Static_assert(W32R_PC_PATH == 256u && W32R_PC_NAME == 64u, "winspool relay string bounds (CP_PATH, driver name)");
_Static_assert(W32R_HIVE_STAGE == 1u, "fx-xf5 hive STAGE action");
_Static_assert(W32R_HIVE_LOAD == 2u, "fx-xf5 hive LOAD action");
_Static_assert(W32R_HIVE_UNLOAD == 3u, "fx-xf5 hive UNLOAD action");
_Static_assert(W32R_HIVE_SAVE == 4u, "fx-xf5 hive SAVE action");
_Static_assert(W32R_HIVE_READ == 5u, "fx-xf5 hive READ action");
_Static_assert(W32R_HIVE_REPLACE == 6u, "fx-xf5 hive REPLACE action");
_Static_assert(W32R_HIVE_SYSTEM == 1u, "fx-xf5 REPLACE disposition: machine hive");
_Static_assert(W32R_HIVE_FILE == 2u, "fx-xf5 REPLACE disposition: loaded hive");
_Static_assert(W32R_HIVE_MAX == 4u * 1024u * 1024u, "fx-xf5 hive file limit (WINREG_FILE_MAX)");
_Static_assert(W32R_HIVE_STAGES == 4u, "fx-xf5 concurrent hive stages");
_Static_assert(W32R_HIVE_REOPEN == 2u, "fx-xf5 round 3 UNLOAD disposition: hand the files again");
_Static_assert(W32R_HIVE_SLOTS == 2u && W32R_HIVE_SLOTS == CIUKI_SECURITY_FILE_SLOTS, "fx-xf5 round 3 handed files: hive and log");
_Static_assert(W32R_KEY_LOADED == 1u, "fx-xf5 OPEN/CREATE reply type: key of a loaded hive");
/* fx-ndis round 13: the device co-installer capture request of ndhelper.exe
 * (final-round merge 2026-12-19: next free registry request number after
 * W32R_PRINT_CONNECT 29). */
_Static_assert(W32R_DRIVER_CAPTURE == 30u, "fx-ndis round 13 co-installer capture RPC");
_Static_assert(W32R_CAPTURE_JOIN == 1u, "fx-ndis round 13 capture JOIN");
_Static_assert(W32R_CAPTURE_PHASE == 2u, "fx-ndis round 13 capture PHASE");
_Static_assert(W32R_CAPTURE_OWNER == 3u, "fx-ndis round 33 capture OWNER: another component's notify object");
_Static_assert(W32R_CAPTURE_TOKEN == 16u, "fx-ndis round 13 capture join token bytes");
/* fx-endsession: W32R_ENDSESSION STATUS of a HOLD session. Key 4 follows the
 * existing 0 pending, 1 accepted, 2 vetoed, 3 held; the disposition bits
 * extend the former 0/1 "fetched" value. No request number is added. */
_Static_assert(W32R_SESSION_STATUS == 4u && W32R_SESSION_HOLD == 0x100u, "G3 end-session STATUS action and HOLD flag");
_Static_assert(W32R_SESSION_REFUSING == 4u, "fx-endsession STATUS key: refused, WM_ENDSESSION(FALSE) in delivery");
_Static_assert(W32R_SESSION_FETCHED == 1u, "fx-endsession STATUS disposition bit: the turn's message was fetched");
_Static_assert(W32R_SESSION_UNREACHABLE == 2u, "fx-endsession STATUS disposition bit: the turn's thread cannot be notified");
/* fx-wormsauto: the window directory record gains its owner (GW_OWNER of another
 * process's window); six 32-bit fields became seven. fx-xprocwin: twenty, the
 * attributes another process's USER reads (Wine 10.0 server/window.c). */
_Static_assert(sizeof(struct w32r_window)==80,"w32r_window size");
_Static_assert(_Alignof(struct w32r_window)==4,"w32r_window alignment");
_Static_assert(__builtin_offsetof(struct w32r_window,hwnd)==0,"w32r_window.hwnd");
_Static_assert(__builtin_offsetof(struct w32r_window,pid)==4,"w32r_window.pid");
_Static_assert(__builtin_offsetof(struct w32r_window,tid)==8,"w32r_window.tid");
_Static_assert(__builtin_offsetof(struct w32r_window,parent)==12,"w32r_window.parent");
_Static_assert(__builtin_offsetof(struct w32r_window,class_atom)==16,"w32r_window.class_atom");
_Static_assert(__builtin_offsetof(struct w32r_window,flags)==20,"w32r_window.flags");
_Static_assert(__builtin_offsetof(struct w32r_window,owner)==24,"w32r_window.owner");
_Static_assert(__builtin_offsetof(struct w32r_window,exstyle)==28,"w32r_window.exstyle");
_Static_assert(__builtin_offsetof(struct w32r_window,id)==32,"w32r_window.id");
_Static_assert(__builtin_offsetof(struct w32r_window,instance)==36,"w32r_window.instance");
_Static_assert(__builtin_offsetof(struct w32r_window,state)==40,"w32r_window.state");
_Static_assert(__builtin_offsetof(struct w32r_window,window_left)==44,"w32r_window.window_left");
_Static_assert(__builtin_offsetof(struct w32r_window,window_top)==48,"w32r_window.window_top");
_Static_assert(__builtin_offsetof(struct w32r_window,window_right)==52,"w32r_window.window_right");
_Static_assert(__builtin_offsetof(struct w32r_window,window_bottom)==56,"w32r_window.window_bottom");
_Static_assert(__builtin_offsetof(struct w32r_window,client_left)==60,"w32r_window.client_left");
_Static_assert(__builtin_offsetof(struct w32r_window,client_top)==64,"w32r_window.client_top");
_Static_assert(__builtin_offsetof(struct w32r_window,client_right)==68,"w32r_window.client_right");
_Static_assert(__builtin_offsetof(struct w32r_window,client_bottom)==72,"w32r_window.client_bottom");
_Static_assert(__builtin_offsetof(struct w32r_window,z)==76,"w32r_window.z");
_Static_assert(W32R_WINDOW_UNICODE==1u,"fx-xprocwin w32r_window.state unicode bit");
_Static_assert(W32R_WINDOW_EXTRA_SHIFT==16u && (4096u<<W32R_WINDOW_EXTRA_SHIFT)>>W32R_WINDOW_EXTRA_SHIFT==4096u,"fx-xprocwin round 2 w32r_window.state extra-byte count");
_Static_assert(W32R_USER_CLEANUP==0x10au && W32R_WINDOW_PLACE==0x10bu && W32R_WINDOW_CHILDREN==0x10cu,"fx-xprocwin window tree RPCs");
_Static_assert(sizeof(struct w32r_window_place)==40,"w32r_window_place size");
_Static_assert(_Alignof(struct w32r_window_place)==4,"w32r_window_place alignment");
_Static_assert(__builtin_offsetof(struct w32r_window_place,hwnd)==0,"w32r_window_place.hwnd");
_Static_assert(__builtin_offsetof(struct w32r_window_place,window_left)==4,"w32r_window_place.window_left");
_Static_assert(__builtin_offsetof(struct w32r_window_place,window_top)==8,"w32r_window_place.window_top");
_Static_assert(__builtin_offsetof(struct w32r_window_place,window_right)==12,"w32r_window_place.window_right");
_Static_assert(__builtin_offsetof(struct w32r_window_place,window_bottom)==16,"w32r_window_place.window_bottom");
_Static_assert(__builtin_offsetof(struct w32r_window_place,client_left)==20,"w32r_window_place.client_left");
_Static_assert(__builtin_offsetof(struct w32r_window_place,client_top)==24,"w32r_window_place.client_top");
_Static_assert(__builtin_offsetof(struct w32r_window_place,client_right)==28,"w32r_window_place.client_right");
_Static_assert(__builtin_offsetof(struct w32r_window_place,client_bottom)==32,"w32r_window_place.client_bottom");
_Static_assert(__builtin_offsetof(struct w32r_window_place,z)==36,"w32r_window_place.z");
_Static_assert(W32R_PLACE_MAX==1638u,"fx-xprocwin PLACE entries per request (W32R_DATA / 40)");
_Static_assert(W32R_WINDOW_REPLY_MAX==1101u,"fx-xprocwin round 7 window record reply bound (80 + W32R_NAME)");
_Static_assert(sizeof(((struct ciuki_security_launch *)0)->reserved)==8,"ciuki_security_launch reserved extent");
_Static_assert(sizeof(((struct ciuki_security_console *)0)->reserved)==12,"ciuki_security_console reserved extent");
_Static_assert(sizeof(((struct ciuki_security_link *)0)->reserved)==8,"ciuki_security_link reserved extent");
_Static_assert(sizeof(((struct ciuki_security_remote *)0)->peer)==48,"ciuki_security_remote peer extent");
_Static_assert(sizeof(((struct ciuki_security_remote *)0)->reserved)==28,"ciuki_security_remote reserved extent");
_Static_assert(sizeof(((struct ciuki_proc_session_record *)0)->name)==32,"ciuki_proc_session_record name extent");
_Static_assert(sizeof(((struct ciuki_proc_session_record *)0)->reserved)==8,"ciuki_proc_session_record reserved extent");
_Static_assert(sizeof(((struct ciuki_proc_creator_record *)0)->name)==32,"ciuki_proc_creator_record name extent");
_Static_assert(sizeof(((struct ciuki_proc_creator_record *)0)->reserved)==8,"ciuki_proc_creator_record reserved extent");
_Static_assert(sizeof(((struct ciuki_proc_creator_record *)0)->creators)==16,"ciuki_proc_creator_record creators extent");
_Static_assert(sizeof(((struct ciuki_power_system *)0)->reserved)==8,"ciuki_power_system reserved extent");
_Static_assert(sizeof(((struct ciuki_system_font *)0)->source)==260,"ciuki_system_font source extent");
_Static_assert(sizeof(((struct ciuki_system_font *)0)->leaf)==128,"ciuki_system_font leaf extent");

/* Only the numeric GDI flag is checked here; permit the oracle's native
 * 64-bit fallback when the sandbox cannot execute its i386 probe. */
#if !defined(__i386__) && !defined(W32_HOST_MODEL)
#define W32_HOST_MODEL
#define ABI_LOCAL_HOST_MODEL
#endif
/* fx-gtantdll: XP x86 loader records have native pointers. The ABI
 * runner compiles this section with -m32 even without i386 execution. */
#include "../../sdk/win32/include/w32/ldr.h"
_Static_assert(offsetof(struct w32_module, entry) == 0, "LDR heap allocation base");
_Static_assert(sizeof(((struct w32_loader *)0)->hash) == 32 * sizeof(LIST_ENTRY), "LDR hash heads");
#if defined(__i386__)
#define XP_OFFSET(record, field, offset) \
    _Static_assert(offsetof(struct record, field) == (offset), #record "." #field)
_Static_assert(offsetof(RTL_CRITICAL_SECTION, OwningThread) == 0x0c, "XP loader lock owner");
_Static_assert(sizeof(struct w32_ldr_entry) == 0x50, "XP w32_ldr_entry");
XP_OFFSET(w32_ldr_entry, InLoadOrderLinks, 0x00);
XP_OFFSET(w32_ldr_entry, InMemoryOrderLinks, 0x08);
XP_OFFSET(w32_ldr_entry, InInitializationOrderLinks, 0x10);
XP_OFFSET(w32_ldr_entry, DllBase, 0x18);
XP_OFFSET(w32_ldr_entry, EntryPoint, 0x1c);
XP_OFFSET(w32_ldr_entry, SizeOfImage, 0x20);
XP_OFFSET(w32_ldr_entry, FullDllName, 0x24);
XP_OFFSET(w32_ldr_entry, BaseDllName, 0x2c);
XP_OFFSET(w32_ldr_entry, Flags, 0x34);
XP_OFFSET(w32_ldr_entry, LoadCount, 0x38);
XP_OFFSET(w32_ldr_entry, TlsIndex, 0x3a);
XP_OFFSET(w32_ldr_entry, HashLinks, 0x3c);
XP_OFFSET(w32_ldr_entry, SectionPointer, 0x3c);
XP_OFFSET(w32_ldr_entry, CheckSum, 0x40);
XP_OFFSET(w32_ldr_entry, TimeDateStamp, 0x44);
XP_OFFSET(w32_ldr_entry, LoadedImports, 0x44);
XP_OFFSET(w32_ldr_entry, EntryPointActivationContext, 0x48);
XP_OFFSET(w32_ldr_entry, PatchInformation, 0x4c);
_Static_assert(sizeof(struct w32_peb_ldr) == 0x28, "XP w32_peb_ldr");
XP_OFFSET(w32_peb_ldr, Length, 0x00);
XP_OFFSET(w32_peb_ldr, Initialized, 0x04);
XP_OFFSET(w32_peb_ldr, padding, 0x05);
XP_OFFSET(w32_peb_ldr, SsHandle, 0x08);
XP_OFFSET(w32_peb_ldr, InLoadOrderModuleList, 0x0c);
XP_OFFSET(w32_peb_ldr, InMemoryOrderModuleList, 0x14);
XP_OFFSET(w32_peb_ldr, InInitializationOrderModuleList, 0x1c);
XP_OFFSET(w32_peb_ldr, EntryInProgress, 0x24);
_Static_assert(sizeof(struct w32_peb) == 0x210, "XP w32_peb");
XP_OFFSET(w32_peb, InheritedAddressSpace, 0x00);
XP_OFFSET(w32_peb, ReadImageFileExecOptions, 0x01);
XP_OFFSET(w32_peb, BeingDebugged, 0x02);
XP_OFFSET(w32_peb, padding, 0x03);
XP_OFFSET(w32_peb, Mutant, 0x04);
XP_OFFSET(w32_peb, ImageBaseAddress, 0x08);
XP_OFFSET(w32_peb, Ldr, 0x0c);
XP_OFFSET(w32_peb, ProcessParameters, 0x10);
XP_OFFSET(w32_peb, SubSystemData, 0x14);
XP_OFFSET(w32_peb, ProcessHeap, 0x18);
XP_OFFSET(w32_peb, FastPebLock, 0x1c);
XP_OFFSET(w32_peb, FastPebLockRoutine, 0x20);
XP_OFFSET(w32_peb, FastPebUnlockRoutine, 0x24);
XP_OFFSET(w32_peb, EnvironmentUpdateCount, 0x28);
XP_OFFSET(w32_peb, KernelCallbackTable, 0x2c);
XP_OFFSET(w32_peb, SystemReserved, 0x30);
XP_OFFSET(w32_peb, AtlThunkSListPtr32, 0x34);
XP_OFFSET(w32_peb, FreeList, 0x38);
XP_OFFSET(w32_peb, TlsExpansionCounter, 0x3c);
XP_OFFSET(w32_peb, TlsBitmap, 0x40);
XP_OFFSET(w32_peb, TlsBitmapBits, 0x44);
XP_OFFSET(w32_peb, ReadOnlySharedMemoryBase, 0x4c);
XP_OFFSET(w32_peb, ReadOnlySharedMemoryHeap, 0x50);
XP_OFFSET(w32_peb, ReadOnlyStaticServerData, 0x54);
XP_OFFSET(w32_peb, AnsiCodePageData, 0x58);
XP_OFFSET(w32_peb, OemCodePageData, 0x5c);
XP_OFFSET(w32_peb, UnicodeCaseTableData, 0x60);
XP_OFFSET(w32_peb, NumberOfProcessors, 0x64);
XP_OFFSET(w32_peb, NtGlobalFlag, 0x68);
XP_OFFSET(w32_peb, padding6c, 0x6c);
XP_OFFSET(w32_peb, CriticalSectionTimeout, 0x70);
XP_OFFSET(w32_peb, HeapSegmentReserve, 0x78);
XP_OFFSET(w32_peb, HeapSegmentCommit, 0x7c);
XP_OFFSET(w32_peb, HeapDeCommitTotalFreeThreshold, 0x80);
XP_OFFSET(w32_peb, HeapDeCommitFreeBlockThreshold, 0x84);
XP_OFFSET(w32_peb, NumberOfHeaps, 0x88);
XP_OFFSET(w32_peb, MaximumNumberOfHeaps, 0x8c);
XP_OFFSET(w32_peb, ProcessHeaps, 0x90);
XP_OFFSET(w32_peb, GdiSharedHandleTable, 0x94);
XP_OFFSET(w32_peb, ProcessStarterHelper, 0x98);
XP_OFFSET(w32_peb, GdiDCAttributeList, 0x9c);
XP_OFFSET(w32_peb, LoaderLock, 0xa0);
XP_OFFSET(w32_peb, OSMajorVersion, 0xa4);
XP_OFFSET(w32_peb, OSMinorVersion, 0xa8);
XP_OFFSET(w32_peb, OSBuildNumber, 0xac);
XP_OFFSET(w32_peb, OSCSDVersion, 0xae);
XP_OFFSET(w32_peb, OSPlatformId, 0xb0);
XP_OFFSET(w32_peb, ImageSubsystem, 0xb4);
XP_OFFSET(w32_peb, ImageSubsystemMajorVersion, 0xb8);
XP_OFFSET(w32_peb, ImageSubsystemMinorVersion, 0xbc);
XP_OFFSET(w32_peb, ImageProcessAffinityMask, 0xc0);
XP_OFFSET(w32_peb, GdiHandleBuffer, 0xc4);
XP_OFFSET(w32_peb, PostProcessInitRoutine, 0x14c);
XP_OFFSET(w32_peb, TlsExpansionBitmap, 0x150);
XP_OFFSET(w32_peb, TlsExpansionBitmapBits, 0x154);
XP_OFFSET(w32_peb, SessionId, 0x1d4);
XP_OFFSET(w32_peb, AppCompatFlags, 0x1d8);
XP_OFFSET(w32_peb, AppCompatFlagsUser, 0x1e0);
XP_OFFSET(w32_peb, pShimData, 0x1e8);
XP_OFFSET(w32_peb, AppCompatInfo, 0x1ec);
XP_OFFSET(w32_peb, CSDVersion, 0x1f0);
XP_OFFSET(w32_peb, ActivationContextData, 0x1f8);
XP_OFFSET(w32_peb, ProcessAssemblyStorageMap, 0x1fc);
XP_OFFSET(w32_peb, SystemDefaultActivationContextData, 0x200);
XP_OFFSET(w32_peb, SystemAssemblyMap, 0x204);
XP_OFFSET(w32_peb, MinimumStackCommit, 0x208);
XP_OFFSET(w32_peb, padding20c, 0x20c);
XP_OFFSET(w32_teb, Tib.Self, 0x18);
XP_OFFSET(w32_teb, ClientId.UniqueProcess, 0x20);
XP_OFFSET(w32_teb, ClientId.UniqueThread, 0x24);
XP_OFFSET(w32_teb, ThreadLocalStoragePointer, 0x2c);
XP_OFFSET(w32_teb, ProcessEnvironmentBlock, 0x30);
XP_OFFSET(w32_teb, LastErrorValue, 0x34);
XP_OFFSET(w32_teb, TlsSlots, 0xe10);
XP_OFFSET(w32_teb, HeapVirtualAffinity, 0xfa8);
XP_OFFSET(w32_teb, CoreTlsGeneration, 0x1000);
#undef XP_OFFSET
#endif
#include "../../sdk/win32/include/w32/gdi32.h"
_Static_assert(__builtin_types_compatible_p(__typeof__(&w32_gdi_surface_transaction),
    BOOL (W32API *)(BOOL (*)(void *),void *)),"fx-hlmenu6 GDI transaction calling convention");
_Static_assert(__builtin_types_compatible_p(__typeof__(&w32_gdi_surface_write_hook),
    BOOL (W32API *)(HDC,void (*)(void *,const RECT *))),"fx-hlmenu6 exact write hook calling convention");
#include "../../sdk/win32/include/w32/ddraw.h"
_Static_assert(DD_DISPLAY_MAX_MODES==128u && DD_DISPLAY_MAX_MODES==CIUKI_DISPLAY_MAX_MODES,"fx-edid DirectDraw inventory extent");
_Static_assert(sizeof(struct dd_mode)==12,"dd_mode size");
/* fx-scperf: the optional damaged-frame entry is appended after wait_ns. */
_Static_assert(__builtin_offsetof(struct dd_backend,wait_ns)==10*sizeof(void *),"dd_backend.wait_ns");
_Static_assert(__builtin_offsetof(struct dd_backend,frame_rect)==11*sizeof(void *),"dd_backend.frame_rect");
_Static_assert(sizeof(struct dd_backend)==12*sizeof(void *),"dd_backend size");
/* fx-wormsmatch round 2: dd_backend.palette's success answer for a change the display's palette shows. */
_Static_assert(DD_PALETTE_SHOWN==1,"fx-wormsmatch dd_backend.palette shown");
_Static_assert(__builtin_offsetof(struct dd_mode,width)==0,"dd_mode.width");
_Static_assert(__builtin_offsetof(struct dd_mode,height)==4,"dd_mode.height");
_Static_assert(__builtin_offsetof(struct dd_mode,bpp)==8,"dd_mode.bpp");
_Static_assert(sizeof(struct dd_display)==2068,"dd_display size");
/* fx-hlplay round 5: per-mode pitch and CIUKI_DISPLAY_MODE_* bits. */
_Static_assert(sizeof(struct dd_mode_layout)==4,"dd_mode_layout size");
_Static_assert(__builtin_offsetof(struct dd_mode_layout,pitch)==0,"dd_mode_layout.pitch");
_Static_assert(__builtin_offsetof(struct dd_mode_layout,flags)==2,"dd_mode_layout.flags");
_Static_assert(__builtin_offsetof(struct dd_mode_layout,reserved)==3,"dd_mode_layout.reserved");
_Static_assert(__builtin_offsetof(struct dd_display,layout)==1556,"dd_display.layout");
_Static_assert(__builtin_offsetof(struct dd_display,width)==0,"dd_display.width");
_Static_assert(__builtin_offsetof(struct dd_display,height)==4,"dd_display.height");
_Static_assert(__builtin_offsetof(struct dd_display,bpp)==8,"dd_display.bpp");
_Static_assert(__builtin_offsetof(struct dd_display,vram)==12,"dd_display.vram");
_Static_assert(__builtin_offsetof(struct dd_display,count)==16,"dd_display.count");
_Static_assert(__builtin_offsetof(struct dd_display,modes)==20,"dd_display.modes");
/* fx-t20-w32api: existing fixed-width time records and new declarations. */
#include "../../sdk/win32/include/w32/kernel32.h"
/* fx-safedisc round 8 (L4): TEB.ClientId.UniqueThread, read through FS by the USER/GDI inline locks. */
_Static_assert(W32_TEB_THREAD_ID==0x24u,"W32_TEB_THREAD_ID");
/* fx-bc: private cross-DLL OPENFILENAME v4, with every field checked on
 * the target compile and the sandbox's native-width fallback. */
#include "../../sdk/win32/shell/link_dialog.h"
_Static_assert(sizeof(struct link_openfile)==(sizeof(void *)==4?76:136),"link OpenFile size");
_Static_assert(_Alignof(struct link_openfile)==sizeof(void *),"link OpenFile alignment");
#define LINK_FIELD(field,target,native) _Static_assert(__builtin_offsetof(struct link_openfile,field)==(sizeof(void *)==4?(target):(native)),"link OpenFile." #field)
LINK_FIELD(size,0,0);
LINK_FIELD(owner,4,8);
LINK_FIELD(instance,8,16);
LINK_FIELD(filter,12,24);
LINK_FIELD(custom,16,32);
LINK_FIELD(max_custom,20,40);
LINK_FIELD(filter_index,24,44);
LINK_FIELD(file,28,48);
LINK_FIELD(max_file,32,56);
LINK_FIELD(file_title,36,64);
LINK_FIELD(max_title,40,72);
LINK_FIELD(directory,44,80);
LINK_FIELD(title,48,88);
LINK_FIELD(flags,52,96);
LINK_FIELD(file_offset,56,100);
LINK_FIELD(extension_offset,58,102);
LINK_FIELD(extension,60,104);
LINK_FIELD(data,64,112);
LINK_FIELD(hook,68,120);
LINK_FIELD(template_name,72,128);
#undef LINK_FIELD
#include "../../sdk/win32/include/w32/shell_exports.h"
/* fx-bc: the new HDROP query exports carry no new wire records/constants. */
#define ABI_SHELL_EXPORT(name) ABI_SHELL_EXPORT_##name = 1,
enum { W32_SHELL_EXPORTS(ABI_SHELL_EXPORT) };
#undef ABI_SHELL_EXPORT
_Static_assert(ABI_SHELL_EXPORT_DragQueryFileW==1,"DragQueryFileW platform forwarding");
_Static_assert(ABI_SHELL_EXPORT_DragQueryPoint==1,"DragQueryPoint platform forwarding");
_Static_assert(ABI_SHELL_EXPORT_SHGetKnownFolderPath==1,"SHGetKnownFolderPath platform export");
_Static_assert(ABI_SHELL_EXPORT_ShellAboutA==1 && ABI_SHELL_EXPORT_ShellAboutW==1,"fx-aboutui ShellAboutA/W platform exports (no wire record or constant)");
/* fx-gap61 round 3 (NW-9): wab32.dll named properties (MAPINAMEID), Import
 * (WABIMPORTPARAM), Address (ADRPARM) and their constants (Wine mapidefs.h,
 * mingw-w64 wabapi.h/wabdefs.h). Pointer-sized members follow the target. */
#include "../../sdk/win32/include/w32/wab.h"
_Static_assert(MNID_ID==0u && MNID_STRING==1u,"MNID_ID/MNID_STRING");
_Static_assert(MAPI_CREATE==2u,"MAPI_CREATE");
_Static_assert(MAPI_DIALOG==8u,"MAPI_DIALOG");
_Static_assert(WAB_VCARD_FILE==0u && WAB_VCARD_STREAM==1u,"WAB_VCARD_FILE/WAB_VCARD_STREAM");
_Static_assert(MAPI_TO==1u && MAPI_CC==2u && MAPI_BCC==3u,"MAPI_TO/MAPI_CC/MAPI_BCC");
_Static_assert(DIALOG_MODAL==1u,"DIALOG_MODAL");
_Static_assert(MAPI_E_USER_CANCEL==(HRESULT)0x80040113,"MAPI_E_USER_CANCEL");
/* fx-gap61 round 4 (NW-9): IWABObject::LDAPUrl. */
_Static_assert(WABOBJECT_LDAPURL_RETURN_MAILUSER==1u,"WABOBJECT_LDAPURL_RETURN_MAILUSER");
_Static_assert(MAPI_E_NETWORK_ERROR==(HRESULT)0x80040115,"MAPI_E_NETWORK_ERROR");
_Static_assert(sizeof(MAPINAMEID)==3*sizeof(void *),"MAPINAMEID size");
_Static_assert(__builtin_offsetof(MAPINAMEID,lpguid)==0,"MAPINAMEID.lpguid");
_Static_assert(__builtin_offsetof(MAPINAMEID,ulKind)==sizeof(void *),"MAPINAMEID.ulKind");
_Static_assert(__builtin_offsetof(MAPINAMEID,Kind)==2*sizeof(void *),"MAPINAMEID.Kind");
_Static_assert(sizeof(WABIMPORTPARAM)==5*sizeof(void *),"WABIMPORTPARAM size");
_Static_assert(__builtin_offsetof(WABIMPORTPARAM,cbSize)==0,"WABIMPORTPARAM.cbSize");
_Static_assert(__builtin_offsetof(WABIMPORTPARAM,lpAdrBook)==sizeof(void *),"WABIMPORTPARAM.lpAdrBook");
_Static_assert(__builtin_offsetof(WABIMPORTPARAM,hWnd)==2*sizeof(void *),"WABIMPORTPARAM.hWnd");
_Static_assert(__builtin_offsetof(WABIMPORTPARAM,ulFlags)==3*sizeof(void *),"WABIMPORTPARAM.ulFlags");
_Static_assert(__builtin_offsetof(WABIMPORTPARAM,lpszFileName)==4*sizeof(void *),"WABIMPORTPARAM.lpszFileName");
#if UINTPTR_MAX == 0xffffffffu
_Static_assert(sizeof(ADRPARM)==72,"ADRPARM size");
_Static_assert(__builtin_offsetof(ADRPARM,ulFlags)==8,"ADRPARM.ulFlags");
_Static_assert(__builtin_offsetof(ADRPARM,lpszCaption)==36,"ADRPARM.lpszCaption");
_Static_assert(__builtin_offsetof(ADRPARM,cDestFields)==48,"ADRPARM.cDestFields");
_Static_assert(__builtin_offsetof(ADRPARM,nDestFieldFocus)==52,"ADRPARM.nDestFieldFocus");
_Static_assert(__builtin_offsetof(ADRPARM,lppszDestTitles)==56,"ADRPARM.lppszDestTitles");
_Static_assert(__builtin_offsetof(ADRPARM,lpulDestComps)==60,"ADRPARM.lpulDestComps");
_Static_assert(__builtin_offsetof(ADRPARM,lpHierRestriction)==68,"ADRPARM.lpHierRestriction");
#endif
#include "../../sdk/win32/include/w32/mpr.h"
_Static_assert(RESOURCE_CONNECTED==1u,"RESOURCE_CONNECTED");
_Static_assert(RESOURCE_GLOBALNET==2u,"RESOURCE_GLOBALNET");
_Static_assert(RESOURCE_REMEMBERED==3u,"RESOURCE_REMEMBERED");
_Static_assert(RESOURCE_CONTEXT==5u,"RESOURCE_CONTEXT");
_Static_assert(RESOURCETYPE_ANY==0u,"RESOURCETYPE_ANY");
_Static_assert(RESOURCETYPE_DISK==1u,"RESOURCETYPE_DISK");
_Static_assert(RESOURCETYPE_PRINT==2u,"RESOURCETYPE_PRINT");
_Static_assert(RESOURCEUSAGE_CONNECTABLE==1u,"RESOURCEUSAGE_CONNECTABLE");
_Static_assert(RESOURCEUSAGE_CONTAINER==2u,"RESOURCEUSAGE_CONTAINER");
_Static_assert(RESOURCEDISPLAYTYPE_GENERIC==0u,"RESOURCEDISPLAYTYPE_GENERIC");
_Static_assert(RESOURCEDISPLAYTYPE_SERVER==2u,"RESOURCEDISPLAYTYPE_SERVER");
_Static_assert(RESOURCEDISPLAYTYPE_SHARE==3u,"RESOURCEDISPLAYTYPE_SHARE");
_Static_assert(RESOURCEDISPLAYTYPE_NETWORK==6u,"RESOURCEDISPLAYTYPE_NETWORK");
_Static_assert(CONNECT_UPDATE_PROFILE==1u,"CONNECT_UPDATE_PROFILE");
_Static_assert(CONNECT_TEMPORARY==4u,"CONNECT_TEMPORARY");
_Static_assert(CONNECT_INTERACTIVE==8u,"CONNECT_INTERACTIVE");
_Static_assert(CONNECT_PROMPT==16u,"CONNECT_PROMPT");
_Static_assert(CONNECT_REDIRECT==128u,"CONNECT_REDIRECT");
_Static_assert(CONNECT_CURRENT_MEDIA==512u,"CONNECT_CURRENT_MEDIA");
#define MPR_RECORD(T) \
    _Static_assert(sizeof(T)==16+4*sizeof(void *),#T " size"); \
    _Static_assert(_Alignof(T)==_Alignof(void *),#T " align"); \
    _Static_assert(__builtin_offsetof(T,dwScope)==0,#T ".dwScope"); \
    _Static_assert(__builtin_offsetof(T,dwType)==4,#T ".dwType"); \
    _Static_assert(__builtin_offsetof(T,dwDisplayType)==8,#T ".dwDisplayType"); \
    _Static_assert(__builtin_offsetof(T,dwUsage)==12,#T ".dwUsage"); \
    _Static_assert(__builtin_offsetof(T,lpLocalName)==16,#T ".lpLocalName"); \
    _Static_assert(__builtin_offsetof(T,lpRemoteName)==16+sizeof(void *),#T ".lpRemoteName"); \
    _Static_assert(__builtin_offsetof(T,lpComment)==16+2*sizeof(void *),#T ".lpComment"); \
    _Static_assert(__builtin_offsetof(T,lpProvider)==16+3*sizeof(void *),#T ".lpProvider")
_Static_assert(__builtin_types_compatible_p(__typeof__(&WNetRestoreConnectionA),DWORD (W32API *)(HWND,const char *)),"MPR restore ANSI signature");
_Static_assert(__builtin_types_compatible_p(__typeof__(&WNetGetLastErrorA),DWORD (W32API *)(DWORD *,char *,DWORD,char *,DWORD)),"MPR last-error ANSI signature");
_Static_assert(__builtin_types_compatible_p(__typeof__(&WNetRestoreConnectionW),DWORD (W32API *)(HWND,const WCHAR *)),"MPR restore signature");
_Static_assert(__builtin_types_compatible_p(__typeof__(&WNetGetLastErrorW),DWORD (W32API *)(DWORD *,WCHAR *,DWORD,WCHAR *,DWORD)),"MPR last-error signature");
MPR_RECORD(NETRESOURCEA);
MPR_RECORD(NETRESOURCEW);
#undef MPR_RECORD
_Static_assert(sizeof(SYSTEMTIME)==16,"SYSTEMTIME size");
_Static_assert(_Alignof(SYSTEMTIME)==2,"SYSTEMTIME alignment");
_Static_assert(__builtin_offsetof(SYSTEMTIME,year)==0,"SYSTEMTIME.year");
_Static_assert(__builtin_offsetof(SYSTEMTIME,month)==2,"SYSTEMTIME.month");
_Static_assert(__builtin_offsetof(SYSTEMTIME,weekday)==4,"SYSTEMTIME.weekday");
_Static_assert(__builtin_offsetof(SYSTEMTIME,day)==6,"SYSTEMTIME.day");
_Static_assert(__builtin_offsetof(SYSTEMTIME,hour)==8,"SYSTEMTIME.hour");
_Static_assert(__builtin_offsetof(SYSTEMTIME,minute)==10,"SYSTEMTIME.minute");
_Static_assert(__builtin_offsetof(SYSTEMTIME,second)==12,"SYSTEMTIME.second");
_Static_assert(__builtin_offsetof(SYSTEMTIME,milliseconds)==14,"SYSTEMTIME.milliseconds");
_Static_assert(sizeof(TIME_ZONE_INFORMATION)==172,"TIME_ZONE_INFORMATION size");
_Static_assert(_Alignof(TIME_ZONE_INFORMATION)==4,"TIME_ZONE_INFORMATION alignment");
_Static_assert(__builtin_offsetof(TIME_ZONE_INFORMATION,bias)==0,"TIME_ZONE_INFORMATION.bias");
_Static_assert(__builtin_offsetof(TIME_ZONE_INFORMATION,standard_name)==4,"TIME_ZONE_INFORMATION.standard_name");
_Static_assert(sizeof(((TIME_ZONE_INFORMATION *)0)->standard_name)==64,"TIME_ZONE_INFORMATION standard name extent");
_Static_assert(__builtin_offsetof(TIME_ZONE_INFORMATION,standard_date)==68,"TIME_ZONE_INFORMATION.standard_date");
_Static_assert(__builtin_offsetof(TIME_ZONE_INFORMATION,standard_bias)==84,"TIME_ZONE_INFORMATION.standard_bias");
_Static_assert(__builtin_offsetof(TIME_ZONE_INFORMATION,daylight_name)==88,"TIME_ZONE_INFORMATION.daylight_name");
_Static_assert(sizeof(((TIME_ZONE_INFORMATION *)0)->daylight_name)==64,"TIME_ZONE_INFORMATION daylight name extent");
_Static_assert(__builtin_offsetof(TIME_ZONE_INFORMATION,daylight_date)==152,"TIME_ZONE_INFORMATION.daylight_date");
_Static_assert(__builtin_offsetof(TIME_ZONE_INFORMATION,daylight_bias)==168,"TIME_ZONE_INFORMATION.daylight_bias");
_Static_assert(__builtin_types_compatible_p(__typeof__(&SystemTimeToTzSpecificLocalTime),
    BOOL (W32API *)(const TIME_ZONE_INFORMATION *,const SYSTEMTIME *,SYSTEMTIME *)),"UTC to local signature");
_Static_assert(__builtin_types_compatible_p(__typeof__(&TzSpecificLocalTimeToSystemTime),
    BOOL (W32API *)(const TIME_ZONE_INFORMATION *,const SYSTEMTIME *,SYSTEMTIME *)),"local to UTC signature");
#ifdef ABI_LOCAL_HOST_MODEL
#undef W32_HOST_MODEL
#undef ABI_LOCAL_HOST_MODEL
#endif
_Static_assert(GGI_MARK_NONEXISTING_GLYPHS == 1u, "fx-fonts-fallback GGI flag");

#include "../../sdk/win32/include/w32/glu32.h"
/* GLU objects are opaque DLL-owned pointers, never public wire records. */
_Static_assert(__builtin_types_compatible_p(__typeof__(&gluNewQuadric),
    GLUquadric *(W32API *)(void)), "fx-beta-glu opaque quadric factory");
_Static_assert(__builtin_types_compatible_p(__typeof__(&gluNewTess),
    GLUtesselator *(W32API *)(void)), "fx-beta-glu opaque tessellator factory");
_Static_assert(GLU_INVALID_ENUM == 100900, "fx-beta-glu GLU_INVALID_ENUM");
_Static_assert(GLU_INVALID_VALUE == 100901, "fx-beta-glu GLU_INVALID_VALUE");
_Static_assert(GLU_OUT_OF_MEMORY == 100902, "fx-beta-glu GLU_OUT_OF_MEMORY");
_Static_assert(GLU_INCOMPATIBLE_GL_VERSION == 100903, "fx-beta-glu GLU_INCOMPATIBLE_GL_VERSION");
_Static_assert(GLU_VERSION == 100800, "fx-beta-glu GLU_VERSION");
_Static_assert(GLU_EXTENSIONS == 100801, "fx-beta-glu GLU_EXTENSIONS");
_Static_assert(GLU_TRUE == 1, "fx-beta-glu GLU_TRUE");
_Static_assert(GLU_FALSE == 0, "fx-beta-glu GLU_FALSE");
_Static_assert(GLU_SMOOTH == 100000, "fx-beta-glu GLU_SMOOTH");
_Static_assert(GLU_FLAT == 100001, "fx-beta-glu GLU_FLAT");
_Static_assert(GLU_NONE == 100002, "fx-beta-glu GLU_NONE");
_Static_assert(GLU_POINT == 100010, "fx-beta-glu GLU_POINT");
_Static_assert(GLU_LINE == 100011, "fx-beta-glu GLU_LINE");
_Static_assert(GLU_FILL == 100012, "fx-beta-glu GLU_FILL");
_Static_assert(GLU_SILHOUETTE == 100013, "fx-beta-glu GLU_SILHOUETTE");
_Static_assert(GLU_OUTSIDE == 100020, "fx-beta-glu GLU_OUTSIDE");
_Static_assert(GLU_INSIDE == 100021, "fx-beta-glu GLU_INSIDE");
_Static_assert(GLU_TESS_MAX_COORD == 1.0e150, "fx-beta-glu GLU_TESS_MAX_COORD");
_Static_assert(GLU_TESS_WINDING_RULE == 100140, "fx-beta-glu GLU_TESS_WINDING_RULE");
_Static_assert(GLU_TESS_BOUNDARY_ONLY == 100141, "fx-beta-glu GLU_TESS_BOUNDARY_ONLY");
_Static_assert(GLU_TESS_TOLERANCE == 100142, "fx-beta-glu GLU_TESS_TOLERANCE");
_Static_assert(GLU_TESS_WINDING_ODD == 100130, "fx-beta-glu GLU_TESS_WINDING_ODD");
_Static_assert(GLU_TESS_WINDING_NONZERO == 100131, "fx-beta-glu GLU_TESS_WINDING_NONZERO");
_Static_assert(GLU_TESS_WINDING_POSITIVE == 100132, "fx-beta-glu GLU_TESS_WINDING_POSITIVE");
_Static_assert(GLU_TESS_WINDING_NEGATIVE == 100133, "fx-beta-glu GLU_TESS_WINDING_NEGATIVE");
_Static_assert(GLU_TESS_WINDING_ABS_GEQ_TWO == 100134, "fx-beta-glu GLU_TESS_WINDING_ABS_GEQ_TWO");
_Static_assert(GLU_TESS_BEGIN == 100100, "fx-beta-glu GLU_TESS_BEGIN");
_Static_assert(GLU_TESS_VERTEX == 100101, "fx-beta-glu GLU_TESS_VERTEX");
_Static_assert(GLU_TESS_END == 100102, "fx-beta-glu GLU_TESS_END");
_Static_assert(GLU_TESS_ERROR == 100103, "fx-beta-glu GLU_TESS_ERROR");
_Static_assert(GLU_TESS_EDGE_FLAG == 100104, "fx-beta-glu GLU_TESS_EDGE_FLAG");
_Static_assert(GLU_TESS_COMBINE == 100105, "fx-beta-glu GLU_TESS_COMBINE");
_Static_assert(GLU_TESS_BEGIN_DATA == 100106, "fx-beta-glu GLU_TESS_BEGIN_DATA");
_Static_assert(GLU_TESS_VERTEX_DATA == 100107, "fx-beta-glu GLU_TESS_VERTEX_DATA");
_Static_assert(GLU_TESS_END_DATA == 100108, "fx-beta-glu GLU_TESS_END_DATA");
_Static_assert(GLU_TESS_ERROR_DATA == 100109, "fx-beta-glu GLU_TESS_ERROR_DATA");
_Static_assert(GLU_TESS_EDGE_FLAG_DATA == 100110, "fx-beta-glu GLU_TESS_EDGE_FLAG_DATA");
_Static_assert(GLU_TESS_COMBINE_DATA == 100111, "fx-beta-glu GLU_TESS_COMBINE_DATA");
_Static_assert(GLU_TESS_ERROR1 == 100151, "fx-beta-glu GLU_TESS_ERROR1");
_Static_assert(GLU_TESS_ERROR2 == 100152, "fx-beta-glu GLU_TESS_ERROR2");
_Static_assert(GLU_TESS_ERROR3 == 100153, "fx-beta-glu GLU_TESS_ERROR3");
_Static_assert(GLU_TESS_ERROR4 == 100154, "fx-beta-glu GLU_TESS_ERROR4");
_Static_assert(GLU_TESS_ERROR5 == 100155, "fx-beta-glu GLU_TESS_ERROR5");
_Static_assert(GLU_TESS_ERROR6 == 100156, "fx-beta-glu GLU_TESS_ERROR6");
_Static_assert(GLU_TESS_ERROR7 == 100157, "fx-beta-glu GLU_TESS_ERROR7");
_Static_assert(GLU_TESS_ERROR8 == 100158, "fx-beta-glu GLU_TESS_ERROR8");
_Static_assert(GLU_TESS_MISSING_BEGIN_POLYGON == 100151, "fx-beta-glu GLU_TESS_MISSING_BEGIN_POLYGON");
_Static_assert(GLU_TESS_MISSING_BEGIN_CONTOUR == 100152, "fx-beta-glu GLU_TESS_MISSING_BEGIN_CONTOUR");
_Static_assert(GLU_TESS_MISSING_END_POLYGON == 100153, "fx-beta-glu GLU_TESS_MISSING_END_POLYGON");
_Static_assert(GLU_TESS_MISSING_END_CONTOUR == 100154, "fx-beta-glu GLU_TESS_MISSING_END_CONTOUR");
_Static_assert(GLU_TESS_COORD_TOO_LARGE == 100155, "fx-beta-glu GLU_TESS_COORD_TOO_LARGE");
_Static_assert(GLU_TESS_NEED_COMBINE_CALLBACK == 100156, "fx-beta-glu GLU_TESS_NEED_COMBINE_CALLBACK");
_Static_assert(GLU_DISPLAY_MODE == 100204, "fx-beta-glu GLU_DISPLAY_MODE");
_Static_assert(GLU_U_STEP == 100206, "fx-beta-glu GLU_U_STEP");
_Static_assert(GLU_V_STEP == 100207, "fx-beta-glu GLU_V_STEP");
_Static_assert(GLU_OUTLINE_POLYGON == 100240, "fx-beta-glu GLU_OUTLINE_POLYGON");
_Static_assert(GLU_OUTLINE_PATCH == 100241, "fx-beta-glu GLU_OUTLINE_PATCH");
_Static_assert(GLU_CW == 100120, "fx-beta-glu GLU_CW");
_Static_assert(GLU_CCW == 100121, "fx-beta-glu GLU_CCW");
_Static_assert(GLU_INTERIOR == 100122, "fx-beta-glu GLU_INTERIOR");
_Static_assert(GLU_EXTERIOR == 100123, "fx-beta-glu GLU_EXTERIOR");
_Static_assert(GLU_UNKNOWN == 100124, "fx-beta-glu GLU_UNKNOWN");
_Static_assert(GLU_BEGIN == 100100, "fx-beta-glu GLU_BEGIN");
_Static_assert(GLU_VERTEX == 100101, "fx-beta-glu GLU_VERTEX");
_Static_assert(GLU_END == 100102, "fx-beta-glu GLU_END");
_Static_assert(GLU_ERROR == 100103, "fx-beta-glu GLU_ERROR");
_Static_assert(GLU_EDGE_FLAG == 100104, "fx-beta-glu GLU_EDGE_FLAG");
#include <ciuki/present_abi.h>
_Static_assert(W32_DISPLAY_SURFACE==9u,"resident surface action");
_Static_assert(sizeof(struct ciuki_present2d)==60u,"resident surface record size");
_Static_assert(_Alignof(struct ciuki_present2d)==4u,"resident surface record alignment");
_Static_assert(__builtin_offsetof(struct ciuki_present2d,size)==0u,"ciuki_present2d.size");
_Static_assert(__builtin_offsetof(struct ciuki_present2d,operation)==4u,"ciuki_present2d.operation");
_Static_assert(__builtin_offsetof(struct ciuki_present2d,id)==8u,"ciuki_present2d.id");
_Static_assert(__builtin_offsetof(struct ciuki_present2d,source)==12u,"ciuki_present2d.source");
_Static_assert(__builtin_offsetof(struct ciuki_present2d,x)==16u,"ciuki_present2d.x");
_Static_assert(__builtin_offsetof(struct ciuki_present2d,y)==20u,"ciuki_present2d.y");
_Static_assert(__builtin_offsetof(struct ciuki_present2d,width)==24u,"ciuki_present2d.width");
_Static_assert(__builtin_offsetof(struct ciuki_present2d,height)==28u,"ciuki_present2d.height");
_Static_assert(__builtin_offsetof(struct ciuki_present2d,source_x)==32u,"ciuki_present2d.source_x");
_Static_assert(__builtin_offsetof(struct ciuki_present2d,source_y)==36u,"ciuki_present2d.source_y");
_Static_assert(__builtin_offsetof(struct ciuki_present2d,colour)==40u,"ciuki_present2d.colour");
_Static_assert(__builtin_offsetof(struct ciuki_present2d,address)==44u,"ciuki_present2d.address");
_Static_assert(__builtin_offsetof(struct ciuki_present2d,pitch)==48u,"ciuki_present2d.pitch");
_Static_assert(__builtin_offsetof(struct ciuki_present2d,primary)==52u,"ciuki_present2d.primary");
_Static_assert(__builtin_offsetof(struct ciuki_present2d,flags)==56u,"ciuki_present2d.flags");
_Static_assert(CIUKI_PRESENT2D_NOVSYNC==1u,"resident NOVSYNC");
_Static_assert(CIUKI_PRESENT2D_DONOTWAIT==2u,"resident DONOTWAIT");
_Static_assert(CIUKI_PRESENT2D_CREATE==1u,"resident CREATE");
_Static_assert(CIUKI_PRESENT2D_DESTROY==2u,"resident DESTROY");
_Static_assert(CIUKI_PRESENT2D_FILL==3u,"resident FILL");
_Static_assert(CIUKI_PRESENT2D_COPY==4u,"resident COPY");
_Static_assert(CIUKI_PRESENT2D_WRITE==5u,"resident WRITE");
_Static_assert(CIUKI_PRESENT2D_READ==6u,"resident READ");
_Static_assert(CIUKI_PRESENT2D_SHOW==7u,"resident SHOW");
_Static_assert(CIUKI_PRESENT2D_PRIMARY==0u,"resident PRIMARY");
_Static_assert(CIUKI_PRESENT2D_OFFSCREEN==1u,"resident OFFSCREEN");
_Static_assert(W32_DISPLAY_CAPTURE == 6u, "fx-keys2 one-shot capture action");
/* fx-glwindow: the desktop's GPU window regions (W32_DISPLAY_DRAWABLE). */
_Static_assert(W32_DISPLAY_COMPOSE == 8u, "fx-u13glerror composition action");
_Static_assert(W32_DISPLAY_BLACK == 2u, "fx-modeseam neutral handover");
_Static_assert(W32_DISPLAY_GRACE_MS == 1500u, "fx-modeseam bounded handover");
_Static_assert(W32_DISPLAY_DRAWABLE == 7u, "fx-glwindow drawable action");
_Static_assert(CIUKI_DRAWABLE_VERSION == 1u && CIUKI_DRAWABLE_BOXES == 32u && CIUKI_DRAWABLE_DESTROY == 1u, "fx-glwindow drawable constants");
_Static_assert(sizeof(struct ciuki_drawable_box) == 16u && _Alignof(struct ciuki_drawable_box) == 4u, "drawable box size");
_Static_assert(__builtin_offsetof(struct ciuki_drawable_box, x1) == 0u, "ciuki_drawable_box.x1");
_Static_assert(__builtin_offsetof(struct ciuki_drawable_box, y1) == 4u, "ciuki_drawable_box.y1");
_Static_assert(__builtin_offsetof(struct ciuki_drawable_box, x2) == 8u, "ciuki_drawable_box.x2");
_Static_assert(__builtin_offsetof(struct ciuki_drawable_box, y2) == 12u, "ciuki_drawable_box.y2");
_Static_assert(sizeof(struct ciuki_present_drawable) == 544u && _Alignof(struct ciuki_present_drawable) == 4u, "drawable record size");
_Static_assert(__builtin_offsetof(struct ciuki_present_drawable, version) == 0u, "ciuki_present_drawable.version");
_Static_assert(__builtin_offsetof(struct ciuki_present_drawable, size) == 4u, "ciuki_present_drawable.size");
_Static_assert(__builtin_offsetof(struct ciuki_present_drawable, x) == 8u, "ciuki_present_drawable.x");
_Static_assert(__builtin_offsetof(struct ciuki_present_drawable, y) == 12u, "ciuki_present_drawable.y");
_Static_assert(__builtin_offsetof(struct ciuki_present_drawable, width) == 16u, "ciuki_present_drawable.width");
_Static_assert(__builtin_offsetof(struct ciuki_present_drawable, height) == 20u, "ciuki_present_drawable.height");
_Static_assert(__builtin_offsetof(struct ciuki_present_drawable, count) == 24u, "ciuki_present_drawable.count");
_Static_assert(__builtin_offsetof(struct ciuki_present_drawable, stamp) == 28u, "ciuki_present_drawable.stamp");
_Static_assert(__builtin_offsetof(struct ciuki_present_drawable, boxes) == 32u, "ciuki_present_drawable.boxes");
_Static_assert(sizeof(((struct ciuki_present_drawable *)0)->boxes) == 32u*16u, "ciuki_present_drawable.boxes extent");
/* fx-glwindow: the native libGL windowed swap record (sdk/libgl/include/ciuki/gl.h). */
#include "../../sdk/libgl/include/ciuki/gl.h"
_Static_assert(sizeof(struct ciuki_gl_window) == 36u && _Alignof(struct ciuki_gl_window) == 4u, "ciuki_gl_window size");
_Static_assert(__builtin_offsetof(struct ciuki_gl_window, size) == 0u, "ciuki_gl_window.size");
_Static_assert(__builtin_offsetof(struct ciuki_gl_window, handle) == 4u, "ciuki_gl_window.handle");
_Static_assert(__builtin_offsetof(struct ciuki_gl_window, generation) == 8u, "ciuki_gl_window.generation");
_Static_assert(__builtin_offsetof(struct ciuki_gl_window, width) == 12u, "ciuki_gl_window.width");
_Static_assert(__builtin_offsetof(struct ciuki_gl_window, height) == 16u, "ciuki_gl_window.height");
_Static_assert(__builtin_offsetof(struct ciuki_gl_window, stamp) == 20u, "ciuki_gl_window.stamp");
_Static_assert(__builtin_offsetof(struct ciuki_gl_window, boxes) == 24u, "ciuki_gl_window.boxes");
_Static_assert(__builtin_offsetof(struct ciuki_gl_window, drawable_width) == 28u, "ciuki_gl_window.drawable_width");
_Static_assert(__builtin_offsetof(struct ciuki_gl_window, drawable_height) == 32u, "ciuki_gl_window.drawable_height");
/* fx-hlplay round 4: GRANT first=NATIVE16 leases the mode's own 16-bit layout. */
_Static_assert(W32_DISPLAY_GRANT_NATIVE16 == 1u, "fx-hlplay native 16-bit lease");
_Static_assert(CIUKI_PRESENT_XRGB1555 == 3u && CIUKI_PRESENT_RGB565 == 2u, "fx-hlplay lease formats");
/* fx-d3dsav round 2: GAMMA first=HARDWARE loads the lease ramp into the colormap. */
_Static_assert(W32_DISPLAY_GAMMA_HARDWARE == 1u, "fx-d3dsav hardware lease gamma");
/* fx-wormsmatch round 2: PALETTE's result on an indexed scanout (no frame needed). */
_Static_assert(W32_DISPLAY_PALETTE_SHOWN == 2u, "fx-wormsmatch PALETTE shown by the DAC");
/* fx-wormsflick: FRAME's result when the frame and its palette went at the vertical retrace. */
_Static_assert(W32_DISPLAY_FRAME_RETRACE == 2u, "fx-wormsflick FRAME shown at the retrace");
/* USER and GDI currently have independent handle/geometry declarations.
 * Namespace USER's conflicting type names inside this combined ABI oracle. */
#define HDC ABI_INPUT_HDC
#define HBRUSH ABI_INPUT_HBRUSH
#define HRGN ABI_INPUT_HRGN
#define POINT ABI_INPUT_POINT
#define RECT ABI_INPUT_RECT
#define FillRect ABI_INPUT_FillRect
#define FrameRect ABI_INPUT_FrameRect
#if !defined(__i386__) && !defined(W32_HOST_MODEL)
#define W32_HOST_MODEL
#define ABI_LOCAL_HOST_MODEL
#endif
#include "../../sdk/win32/include/w32/dinput.h"

/* fx-bc USB PID DirectInput public SDK ABI. */
_Static_assert(sizeof(((struct ciuki_force_control *)0)->direction)==8,"force direction extent");
_Static_assert(sizeof(((struct ciuki_force_control *)0)->parameters)==48,"force parameters extent");
_Static_assert(_Alignof(DIEFFECT)==sizeof(void *),"DIEFFECT alignment");
_Static_assert(_Alignof(IDirectInputEffect)==sizeof(void *),"IDirectInputEffect alignment");
_Static_assert(_Alignof(IDirectInputEffectVtbl)==sizeof(void *),"IDirectInputEffectVtbl alignment");
_Static_assert(DIDFT_FFACTUATOR==0x01000000u,"DIDFT_FFACTUATOR");
_Static_assert(DIDOI_FFACTUATOR==1u,"DIDOI_FFACTUATOR");
_Static_assert(__builtin_offsetof(IDirectInputEffect,lpVtbl)==0,"IDirectInputEffect.lpVtbl");
_Static_assert(DIDC_FORCEFEEDBACK==0x100u,"DIDC_FORCEFEEDBACK");
_Static_assert(DIEDFL_FORCEFEEDBACK==0x100u,"DIEDFL_FORCEFEEDBACK");
_Static_assert(DIEFF_OBJECTIDS==1u,"DIEFF_OBJECTIDS");
_Static_assert(DIEFF_OBJECTOFFSETS==2u,"DIEFF_OBJECTOFFSETS");
_Static_assert(DIEFF_CARTESIAN==0x10u,"DIEFF_CARTESIAN");
_Static_assert(DIEFF_POLAR==0x20u,"DIEFF_POLAR");
_Static_assert(DIEFF_SPHERICAL==0x40u,"DIEFF_SPHERICAL");
_Static_assert(DIEFT_ALL==0u,"DIEFT_ALL");
_Static_assert(DIEFT_CONSTANTFORCE==1u,"DIEFT_CONSTANTFORCE");
_Static_assert(DIEFT_RAMPFORCE==2u,"DIEFT_RAMPFORCE");
_Static_assert(DIEFT_PERIODIC==3u,"DIEFT_PERIODIC");
_Static_assert(DIEFT_CONDITION==4u,"DIEFT_CONDITION");
_Static_assert(DIEP_DURATION==1u,"DIEP_DURATION");
_Static_assert(DIEP_SAMPLEPERIOD==2u,"DIEP_SAMPLEPERIOD");
_Static_assert(DIEP_GAIN==4u,"DIEP_GAIN");
_Static_assert(DIEP_TRIGGERBUTTON==8u,"DIEP_TRIGGERBUTTON");
_Static_assert(DIEP_TRIGGERREPEATINTERVAL==0x10u,"DIEP_TRIGGERREPEATINTERVAL");
_Static_assert(DIEP_AXES==0x20u,"DIEP_AXES");
_Static_assert(DIEP_DIRECTION==0x40u,"DIEP_DIRECTION");
_Static_assert(DIEP_ENVELOPE==0x80u,"DIEP_ENVELOPE");
_Static_assert(DIEP_TYPESPECIFICPARAMS==0x100u,"DIEP_TYPESPECIFICPARAMS");
_Static_assert(DIEP_STARTDELAY==0x200u,"DIEP_STARTDELAY");
_Static_assert(DIEP_ALLPARAMS==0x3ffu,"DIEP_ALLPARAMS");
_Static_assert(DIEP_START==0x20000000u,"DIEP_START");
_Static_assert(DIEP_NORESTART==0x40000000u,"DIEP_NORESTART");
_Static_assert(DIEP_NODOWNLOAD==0x80000000u,"DIEP_NODOWNLOAD");
_Static_assert(DIES_SOLO==1u,"DIES_SOLO");
_Static_assert(DIES_NODOWNLOAD==0x80000000u,"DIES_NODOWNLOAD");
_Static_assert(DIEGES_PLAYING==1u,"DIEGES_PLAYING");
_Static_assert(DISFFC_RESET==1u,"DISFFC_RESET");
_Static_assert(DISFFC_STOPALL==2u,"DISFFC_STOPALL");
_Static_assert(DISFFC_PAUSE==3u,"DISFFC_PAUSE");
_Static_assert(DISFFC_CONTINUE==4u,"DISFFC_CONTINUE");
_Static_assert(DISFFC_SETACTUATORSON==5u,"DISFFC_SETACTUATORSON");
_Static_assert(DISFFC_SETACTUATORSOFF==6u,"DISFFC_SETACTUATORSOFF");
_Static_assert(DIGFFS_EMPTY==1u,"DIGFFS_EMPTY");
_Static_assert(DIGFFS_STOPPED==2u,"DIGFFS_STOPPED");
_Static_assert(DIGFFS_PAUSED==4u,"DIGFFS_PAUSED");
_Static_assert(DIGFFS_ACTUATORSON==0x10u,"DIGFFS_ACTUATORSON");
_Static_assert(DIGFFS_ACTUATORSOFF==0x20u,"DIGFFS_ACTUATORSOFF");
_Static_assert(DI_DOWNLOADSKIPPED==(HRESULT)3,"DI_DOWNLOADSKIPPED");
_Static_assert(DIERR_DEVICEFULL==(HRESULT)0x80040201u,"DIERR_DEVICEFULL");
_Static_assert(DIERR_EFFECTPLAYING==(HRESULT)0x80040208u,"DIERR_EFFECTPLAYING");
_Static_assert(DIERR_NOTEXCLUSIVEACQUIRED==(HRESULT)0x80040205u,"DIERR_NOTEXCLUSIVEACQUIRED");
_Static_assert(DIERR_INCOMPLETEEFFECT==(HRESULT)0x80040206u,"DIERR_INCOMPLETEEFFECT");
_Static_assert(DIERR_NOTDOWNLOADED==(HRESULT)0x80040200u,"DIERR_NOTDOWNLOADED");
_Static_assert(DIERR_MOREDATA==(HRESULT)0x80040202u,"DIERR_MOREDATA");
_Static_assert((uintptr_t)DIPROP_FFGAIN==7,"DIPROP_FFGAIN");
_Static_assert((uintptr_t)DIPROP_AUTOCENTER==9,"DIPROP_AUTOCENTER");
_Static_assert(sizeof(DIENVELOPE)==20,"DIENVELOPE size");
_Static_assert(_Alignof(DIENVELOPE)==4,"DIENVELOPE alignment");
_Static_assert(__builtin_offsetof(DIENVELOPE,dwSize)==0,"DIENVELOPE.dwSize");
_Static_assert(__builtin_offsetof(DIENVELOPE,dwAttackLevel)==4,"DIENVELOPE.dwAttackLevel");
_Static_assert(__builtin_offsetof(DIENVELOPE,dwAttackTime)==8,"DIENVELOPE.dwAttackTime");
_Static_assert(__builtin_offsetof(DIENVELOPE,dwFadeLevel)==12,"DIENVELOPE.dwFadeLevel");
_Static_assert(__builtin_offsetof(DIENVELOPE,dwFadeTime)==16,"DIENVELOPE.dwFadeTime");
_Static_assert(sizeof(DICONSTANTFORCE)==4,"DICONSTANTFORCE size");
_Static_assert(_Alignof(DICONSTANTFORCE)==4,"DICONSTANTFORCE alignment");
_Static_assert(__builtin_offsetof(DICONSTANTFORCE,lMagnitude)==0,"DICONSTANTFORCE.lMagnitude");
_Static_assert(sizeof(DIRAMPFORCE)==8,"DIRAMPFORCE size");
_Static_assert(_Alignof(DIRAMPFORCE)==4,"DIRAMPFORCE alignment");
_Static_assert(__builtin_offsetof(DIRAMPFORCE,lStart)==0,"DIRAMPFORCE.lStart");
_Static_assert(__builtin_offsetof(DIRAMPFORCE,lEnd)==4,"DIRAMPFORCE.lEnd");
_Static_assert(sizeof(DIPERIODIC)==16,"DIPERIODIC size");
_Static_assert(_Alignof(DIPERIODIC)==4,"DIPERIODIC alignment");
_Static_assert(__builtin_offsetof(DIPERIODIC,dwMagnitude)==0,"DIPERIODIC.dwMagnitude");
_Static_assert(__builtin_offsetof(DIPERIODIC,lOffset)==4,"DIPERIODIC.lOffset");
_Static_assert(__builtin_offsetof(DIPERIODIC,dwPhase)==8,"DIPERIODIC.dwPhase");
_Static_assert(__builtin_offsetof(DIPERIODIC,dwPeriod)==12,"DIPERIODIC.dwPeriod");
_Static_assert(sizeof(DICONDITION)==24,"DICONDITION size");
_Static_assert(_Alignof(DICONDITION)==4,"DICONDITION alignment");
_Static_assert(__builtin_offsetof(DICONDITION,lOffset)==0,"DICONDITION.lOffset");
_Static_assert(__builtin_offsetof(DICONDITION,lPositiveCoefficient)==4,"DICONDITION.lPositiveCoefficient");
_Static_assert(__builtin_offsetof(DICONDITION,lNegativeCoefficient)==8,"DICONDITION.lNegativeCoefficient");
_Static_assert(__builtin_offsetof(DICONDITION,dwPositiveSaturation)==12,"DICONDITION.dwPositiveSaturation");
_Static_assert(__builtin_offsetof(DICONDITION,dwNegativeSaturation)==16,"DICONDITION.dwNegativeSaturation");
_Static_assert(__builtin_offsetof(DICONDITION,lDeadBand)==20,"DICONDITION.lDeadBand");
_Static_assert(sizeof(DIEFFECTINFOA)==292,"DIEFFECTINFOA size");
_Static_assert(_Alignof(DIEFFECTINFOA)==4,"DIEFFECTINFOA alignment");
_Static_assert(__builtin_offsetof(DIEFFECTINFOA,dwSize)==0,"DIEFFECTINFOA.dwSize");
_Static_assert(__builtin_offsetof(DIEFFECTINFOA,guid)==4,"DIEFFECTINFOA.guid");
_Static_assert(__builtin_offsetof(DIEFFECTINFOA,dwEffType)==20,"DIEFFECTINFOA.dwEffType");
_Static_assert(__builtin_offsetof(DIEFFECTINFOA,dwStaticParams)==24,"DIEFFECTINFOA.dwStaticParams");
_Static_assert(__builtin_offsetof(DIEFFECTINFOA,dwDynamicParams)==28,"DIEFFECTINFOA.dwDynamicParams");
_Static_assert(__builtin_offsetof(DIEFFECTINFOA,tszName)==32,"DIEFFECTINFOA.tszName");
_Static_assert(sizeof(DIEFFECTINFOW)==552,"DIEFFECTINFOW size");
_Static_assert(_Alignof(DIEFFECTINFOW)==4,"DIEFFECTINFOW alignment");
_Static_assert(__builtin_offsetof(DIEFFECTINFOW,dwSize)==0,"DIEFFECTINFOW.dwSize");
_Static_assert(__builtin_offsetof(DIEFFECTINFOW,guid)==4,"DIEFFECTINFOW.guid");
_Static_assert(__builtin_offsetof(DIEFFECTINFOW,dwEffType)==20,"DIEFFECTINFOW.dwEffType");
_Static_assert(__builtin_offsetof(DIEFFECTINFOW,dwStaticParams)==24,"DIEFFECTINFOW.dwStaticParams");
_Static_assert(__builtin_offsetof(DIEFFECTINFOW,dwDynamicParams)==28,"DIEFFECTINFOW.dwDynamicParams");
_Static_assert(__builtin_offsetof(DIEFFECTINFOW,tszName)==32,"DIEFFECTINFOW.tszName");
_Static_assert(sizeof(DIEFFECT)==(sizeof(void *)==4?56:80),"DIEFFECT size");
_Static_assert(__builtin_offsetof(DIEFFECT,dwSize)==(sizeof(void *)==4?0:0),"DIEFFECT.dwSize");
_Static_assert(__builtin_offsetof(DIEFFECT,dwFlags)==(sizeof(void *)==4?4:4),"DIEFFECT.dwFlags");
_Static_assert(__builtin_offsetof(DIEFFECT,dwDuration)==(sizeof(void *)==4?8:8),"DIEFFECT.dwDuration");
_Static_assert(__builtin_offsetof(DIEFFECT,dwSamplePeriod)==(sizeof(void *)==4?12:12),"DIEFFECT.dwSamplePeriod");
_Static_assert(__builtin_offsetof(DIEFFECT,dwGain)==(sizeof(void *)==4?16:16),"DIEFFECT.dwGain");
_Static_assert(__builtin_offsetof(DIEFFECT,dwTriggerButton)==(sizeof(void *)==4?20:20),"DIEFFECT.dwTriggerButton");
_Static_assert(__builtin_offsetof(DIEFFECT,dwTriggerRepeatInterval)==(sizeof(void *)==4?24:24),"DIEFFECT.dwTriggerRepeatInterval");
_Static_assert(__builtin_offsetof(DIEFFECT,cAxes)==(sizeof(void *)==4?28:28),"DIEFFECT.cAxes");
_Static_assert(__builtin_offsetof(DIEFFECT,rgdwAxes)==(sizeof(void *)==4?32:32),"DIEFFECT.rgdwAxes");
_Static_assert(__builtin_offsetof(DIEFFECT,rglDirection)==(sizeof(void *)==4?36:40),"DIEFFECT.rglDirection");
_Static_assert(__builtin_offsetof(DIEFFECT,lpEnvelope)==(sizeof(void *)==4?40:48),"DIEFFECT.lpEnvelope");
_Static_assert(__builtin_offsetof(DIEFFECT,cbTypeSpecificParams)==(sizeof(void *)==4?44:56),"DIEFFECT.cbTypeSpecificParams");
_Static_assert(__builtin_offsetof(DIEFFECT,lpvTypeSpecificParams)==(sizeof(void *)==4?48:64),"DIEFFECT.lpvTypeSpecificParams");
_Static_assert(__builtin_offsetof(DIEFFECT,dwStartDelay)==(sizeof(void *)==4?52:72),"DIEFFECT.dwStartDelay");
_Static_assert(sizeof(IDirectInputEffect)==sizeof(void *),"IDirectInputEffect interface");
_Static_assert(sizeof(IDirectInputEffectVtbl)==13*sizeof(void *),"IDirectInputEffectVtbl size");
_Static_assert(__builtin_offsetof(IDirectInputEffectVtbl,QueryInterface)==0*sizeof(void *),"IDirectInputEffectVtbl.QueryInterface");
_Static_assert(__builtin_offsetof(IDirectInputEffectVtbl,AddRef)==1*sizeof(void *),"IDirectInputEffectVtbl.AddRef");
_Static_assert(__builtin_offsetof(IDirectInputEffectVtbl,Release)==2*sizeof(void *),"IDirectInputEffectVtbl.Release");
_Static_assert(__builtin_offsetof(IDirectInputEffectVtbl,Initialize)==3*sizeof(void *),"IDirectInputEffectVtbl.Initialize");
_Static_assert(__builtin_offsetof(IDirectInputEffectVtbl,GetEffectGuid)==4*sizeof(void *),"IDirectInputEffectVtbl.GetEffectGuid");
_Static_assert(__builtin_offsetof(IDirectInputEffectVtbl,GetParameters)==5*sizeof(void *),"IDirectInputEffectVtbl.GetParameters");
_Static_assert(__builtin_offsetof(IDirectInputEffectVtbl,SetParameters)==6*sizeof(void *),"IDirectInputEffectVtbl.SetParameters");
_Static_assert(__builtin_offsetof(IDirectInputEffectVtbl,Start)==7*sizeof(void *),"IDirectInputEffectVtbl.Start");
_Static_assert(__builtin_offsetof(IDirectInputEffectVtbl,Stop)==8*sizeof(void *),"IDirectInputEffectVtbl.Stop");
_Static_assert(__builtin_offsetof(IDirectInputEffectVtbl,GetEffectStatus)==9*sizeof(void *),"IDirectInputEffectVtbl.GetEffectStatus");
_Static_assert(__builtin_offsetof(IDirectInputEffectVtbl,Download)==10*sizeof(void *),"IDirectInputEffectVtbl.Download");
_Static_assert(__builtin_offsetof(IDirectInputEffectVtbl,Unload)==11*sizeof(void *),"IDirectInputEffectVtbl.Unload");
_Static_assert(__builtin_offsetof(IDirectInputEffectVtbl,Escape)==12*sizeof(void *),"IDirectInputEffectVtbl.Escape");

/* fx-t23noise adds functions only: no records or numeric ABI constants. */
_Static_assert(__builtin_types_compatible_p(__typeof__(&VerLanguageNameA),
    DWORD (W32API *)(DWORD, char *, DWORD)), "VerLanguageNameA signature");
_Static_assert(__builtin_types_compatible_p(__typeof__(&VerLanguageNameW),
    DWORD (W32API *)(DWORD, WCHAR *, DWORD)), "VerLanguageNameW signature");
#ifdef ABI_LOCAL_HOST_MODEL
#undef W32_HOST_MODEL
#undef ABI_LOCAL_HOST_MODEL
#endif
#undef HDC
#undef HBRUSH
#undef HRGN
#undef POINT
#undef RECT
#undef FillRect
#undef FrameRect
_Static_assert(DIEDFL_FORCEFEEDBACK==0x100u,"fx-dsound3d DIEDFL_FORCEFEEDBACK");
_Static_assert(DIDEVTYPE_JOYSTICK==4u,"fx-dsound3d DIDEVTYPE_JOYSTICK");
_Static_assert(DI8DEVTYPE_JOYSTICK==0x14u,"fx-dsound3d DI8DEVTYPE_JOYSTICK");
_Static_assert(DIDFT_POV==16u,"fx-dsound3d DIDFT_POV");
_Static_assert(DIDOI_ASPECTPOSITION==0x100u,"fx-dsound3d DIDOI_ASPECTPOSITION");
_Static_assert(DIDOI_ASPECTVELOCITY==0x200u,"fx-dsound3d DIDOI_ASPECTVELOCITY");
_Static_assert(DIDOI_ASPECTACCEL==0x300u,"fx-dsound3d DIDOI_ASPECTACCEL");
_Static_assert(DIDOI_ASPECTFORCE==0x400u,"fx-dsound3d DIDOI_ASPECTFORCE");
_Static_assert(sizeof(DIJOYSTATE)==80,"fx-dsound3d DIJOYSTATE size");
_Static_assert(_Alignof(DIJOYSTATE)==4,"fx-dsound3d DIJOYSTATE alignment");
_Static_assert(__builtin_offsetof(DIJOYSTATE,lX)==0,"fx-dsound3d DIJOYSTATE.lX");
_Static_assert(__builtin_offsetof(DIJOYSTATE,lY)==4,"fx-dsound3d DIJOYSTATE.lY");
_Static_assert(__builtin_offsetof(DIJOYSTATE,lZ)==8,"fx-dsound3d DIJOYSTATE.lZ");
_Static_assert(__builtin_offsetof(DIJOYSTATE,lRx)==12,"fx-dsound3d DIJOYSTATE.lRx");
_Static_assert(__builtin_offsetof(DIJOYSTATE,lRy)==16,"fx-dsound3d DIJOYSTATE.lRy");
_Static_assert(__builtin_offsetof(DIJOYSTATE,lRz)==20,"fx-dsound3d DIJOYSTATE.lRz");
_Static_assert(__builtin_offsetof(DIJOYSTATE,rglSlider)==24,"fx-dsound3d DIJOYSTATE.rglSlider");
_Static_assert(__builtin_offsetof(DIJOYSTATE,rgdwPOV)==32,"fx-dsound3d DIJOYSTATE.rgdwPOV");
_Static_assert(__builtin_offsetof(DIJOYSTATE,rgbButtons)==48,"fx-dsound3d DIJOYSTATE.rgbButtons");
_Static_assert(sizeof(DIJOYSTATE2)==272,"fx-dsound3d DIJOYSTATE2 size");
_Static_assert(_Alignof(DIJOYSTATE2)==4,"fx-dsound3d DIJOYSTATE2 alignment");
_Static_assert(__builtin_offsetof(DIJOYSTATE2,lX)==0,"fx-dsound3d DIJOYSTATE2.lX");
_Static_assert(__builtin_offsetof(DIJOYSTATE2,lY)==4,"fx-dsound3d DIJOYSTATE2.lY");
_Static_assert(__builtin_offsetof(DIJOYSTATE2,lZ)==8,"fx-dsound3d DIJOYSTATE2.lZ");
_Static_assert(__builtin_offsetof(DIJOYSTATE2,lRx)==12,"fx-dsound3d DIJOYSTATE2.lRx");
_Static_assert(__builtin_offsetof(DIJOYSTATE2,lRy)==16,"fx-dsound3d DIJOYSTATE2.lRy");
_Static_assert(__builtin_offsetof(DIJOYSTATE2,lRz)==20,"fx-dsound3d DIJOYSTATE2.lRz");
_Static_assert(__builtin_offsetof(DIJOYSTATE2,rglSlider)==24,"fx-dsound3d DIJOYSTATE2.rglSlider");
_Static_assert(__builtin_offsetof(DIJOYSTATE2,rgdwPOV)==32,"fx-dsound3d DIJOYSTATE2.rgdwPOV");
_Static_assert(__builtin_offsetof(DIJOYSTATE2,rgbButtons)==48,"fx-dsound3d DIJOYSTATE2.rgbButtons");
_Static_assert(__builtin_offsetof(DIJOYSTATE2,lVX)==176,"fx-dsound3d DIJOYSTATE2.lVX");
_Static_assert(__builtin_offsetof(DIJOYSTATE2,lVY)==180,"fx-dsound3d DIJOYSTATE2.lVY");
_Static_assert(__builtin_offsetof(DIJOYSTATE2,lVZ)==184,"fx-dsound3d DIJOYSTATE2.lVZ");
_Static_assert(__builtin_offsetof(DIJOYSTATE2,lVRx)==188,"fx-dsound3d DIJOYSTATE2.lVRx");
_Static_assert(__builtin_offsetof(DIJOYSTATE2,lVRy)==192,"fx-dsound3d DIJOYSTATE2.lVRy");
_Static_assert(__builtin_offsetof(DIJOYSTATE2,lVRz)==196,"fx-dsound3d DIJOYSTATE2.lVRz");
_Static_assert(__builtin_offsetof(DIJOYSTATE2,rglVSlider)==200,"fx-dsound3d DIJOYSTATE2.rglVSlider");
_Static_assert(__builtin_offsetof(DIJOYSTATE2,lAX)==208,"fx-dsound3d DIJOYSTATE2.lAX");
_Static_assert(__builtin_offsetof(DIJOYSTATE2,lAY)==212,"fx-dsound3d DIJOYSTATE2.lAY");
_Static_assert(__builtin_offsetof(DIJOYSTATE2,lAZ)==216,"fx-dsound3d DIJOYSTATE2.lAZ");
_Static_assert(__builtin_offsetof(DIJOYSTATE2,lARx)==220,"fx-dsound3d DIJOYSTATE2.lARx");
_Static_assert(__builtin_offsetof(DIJOYSTATE2,lARy)==224,"fx-dsound3d DIJOYSTATE2.lARy");
_Static_assert(__builtin_offsetof(DIJOYSTATE2,lARz)==228,"fx-dsound3d DIJOYSTATE2.lARz");
_Static_assert(__builtin_offsetof(DIJOYSTATE2,rglASlider)==232,"fx-dsound3d DIJOYSTATE2.rglASlider");
_Static_assert(__builtin_offsetof(DIJOYSTATE2,lFX)==240,"fx-dsound3d DIJOYSTATE2.lFX");
_Static_assert(__builtin_offsetof(DIJOYSTATE2,lFY)==244,"fx-dsound3d DIJOYSTATE2.lFY");
_Static_assert(__builtin_offsetof(DIJOYSTATE2,lFZ)==248,"fx-dsound3d DIJOYSTATE2.lFZ");
_Static_assert(__builtin_offsetof(DIJOYSTATE2,lFRx)==252,"fx-dsound3d DIJOYSTATE2.lFRx");
_Static_assert(__builtin_offsetof(DIJOYSTATE2,lFRy)==256,"fx-dsound3d DIJOYSTATE2.lFRy");
_Static_assert(__builtin_offsetof(DIJOYSTATE2,lFRz)==260,"fx-dsound3d DIJOYSTATE2.lFRz");
_Static_assert(__builtin_offsetof(DIJOYSTATE2,rglFSlider)==264,"fx-dsound3d DIJOYSTATE2.rglFSlider");

#include <ciuki/bootstat.h>
#include <ciuki/display_driver.h>
_Static_assert(DISPLAY_ATTEMPT_FILES==3,"display 2D, legacy and 3D attempt slots");
#include <ciuki/w32_core.h>
/* fx-oopcom: the CreateProcess creation flags W32_PROCESS accepts (DETACHED_PROCESS, CREATE_NO_WINDOW added). */
_Static_assert(W32_SPAWN_PRIORITY_FLAGS==0x1e0u,"fx-oopcom W32_SPAWN_PRIORITY_FLAGS");
_Static_assert(W32_SPAWN_CREATION_FLAGS==0x1c0003fcu,"fx-oopcom W32_SPAWN_CREATION_FLAGS");
_Static_assert(W32_STARTF_NO_CONSOLE==0x40000000u && W32_STARTF_NO_WINDOW==0x20000000u &&
               W32_STARTF_CONSOLE_PRIVATE==0x60000000u,"fx-followups8 private startup flag bits");
_Static_assert(W32_CONSOLE_FLAG_NO_CONSOLE==0x80000000u && W32_CONSOLE_FLAG_NO_WINDOW==0x40000000u,
               "fx-followups8 console creation flag bits");
/* fx-cxrevcd: mounted filesystem capabilities cross the disk wire. */
_Static_assert(sizeof(struct ciuki_w32_disk_info)==160,"disk info extent");
_Static_assert(__builtin_offsetof(struct ciuki_w32_disk_info,drives)==0,"disk info drives");
_Static_assert(__builtin_offsetof(struct ciuki_w32_disk_info,type)==4,"disk info type");
_Static_assert(__builtin_offsetof(struct ciuki_w32_disk_info,serial)==8,"disk info serial");
_Static_assert(__builtin_offsetof(struct ciuki_w32_disk_info,cluster_bytes)==12,"disk info cluster_bytes");
_Static_assert(__builtin_offsetof(struct ciuki_w32_disk_info,sector_bytes)==16,"disk info sector_bytes");
_Static_assert(__builtin_offsetof(struct ciuki_w32_disk_info,max_component)==20,"disk info max_component");
_Static_assert(__builtin_offsetof(struct ciuki_w32_disk_info,free_low)==24,"disk info free_low");
_Static_assert(__builtin_offsetof(struct ciuki_w32_disk_info,free_high)==28,"disk info free_high");
_Static_assert(__builtin_offsetof(struct ciuki_w32_disk_info,total_low)==32,"disk info total_low");
_Static_assert(__builtin_offsetof(struct ciuki_w32_disk_info,total_high)==36,"disk info total_high");
_Static_assert(__builtin_offsetof(struct ciuki_w32_disk_info,label)==40,"disk info label");
_Static_assert(__builtin_offsetof(struct ciuki_w32_disk_info,filesystem)==140,"disk info filesystem");
_Static_assert(__builtin_offsetof(struct ciuki_w32_disk_info,filesystem_flags)==156,"disk info filesystem_flags");
#include <ciuki/w32_transport.h>
_Static_assert(W32_WAIT_SERVICES == 2u, "fx-w32idle service wait flag");
_Static_assert(W32_WAIT_SESSION == 4u, "fx-w32idle session-only wait flag");
_Static_assert(W32_WAIT_SERVICE == 0x104u, "fx-w32idle internal transport result");
_Static_assert(W32_SVC_WAIT == 7u, "fx-w32idle native service wait");
_Static_assert(W32_SVC_NOTIFY == 8u, "fx-w32idle session notification");
_Static_assert(W32_SVC_SESSION == 9u, "fx-w32idle consume notification");
_Static_assert(W32_SVC_LISTEN == 10u, "fx-acceptwake W32 listening descriptor");
_Static_assert(W32_SVC_RECONNECT == 11u, "authenticated desktop reconnect");
_Static_assert(DESK_V3_SESSION_MINOR == 1u, "v3 session minor");
_Static_assert(DESK_V3_SHELL_READY == 112u, "native shell-ready event");
/* fx-deskaccel round 2: DESK_SCROLL, the ScrollWindowEx/ScrollDC hint. */
_Static_assert(DESK_SCROLL == 118u, "fx-deskaccel scroll hint opcode, next after DESK_V3_TRACK_OUTLINE 117");
_Static_assert((unsigned)DESK_SCROLL > (unsigned)DESK_V3_TRACK_OUTLINE, "scroll hint in the shared v2/v3 opcode space");
_Static_assert(DESK_SCROLL_BYTES == 24u, "scroll hint payload: i32 x, y, w, h, dx, dy");
_Static_assert(DESK_SCROLL_MAX == 32767, "scroll hint translation bound");
_Static_assert(sizeof(((struct desk_packet *)0)->scroll_dx) == 4 && sizeof(((struct desk_packet *)0)->scroll_dy) == 4, "decoded scroll translation");
_Static_assert(__builtin_offsetof(struct desk_packet, scroll_dy) == __builtin_offsetof(struct desk_packet, scroll_dx) + 4, "decoded scroll translation order");
_Static_assert(DESK_CLOSE_USER == 0u && DESK_CLOSE_RESTART == 1u &&
    DESK_CLOSE_SHUTDOWN == 2u && DESK_CLOSE_LOGOFF == 3u && DESK_CLOSE_DOSMODE == 4u, "close reasons");
/* sec-k06: additive token kind; transport reuses the existing object record. */
_Static_assert(W32_OBJ_TOKEN == 15, "sec-k06 query-token object kind");
_Static_assert(W32_MSG_INPUT_IDLE == 13u, "fx-q3hang input-idle query action");
_Static_assert(W32_S_LAUNCH_FEEDBACK == 14, "fx-launchfb desktop query");
_Static_assert(W32_S_LAUNCH_IDLE == 15, "fx-launchfb GetMessage completion");
_Static_assert(W32_F_COMM == 22, "fx-hlutils COM control action");
/* fx-gap61 w32r3: directory change notifications (file service actions, waitable object kind). */
_Static_assert(W32_F_WATCH == 23 && W32_F_WATCH_NEXT == 24, "fx-gap61 w32r3 change notification actions");
_Static_assert(W32_OBJ_CHANGE == 16, "fx-gap61 w32r3 change notification object kind");
/* fx-ntfswrite round 4: DeviceIoControl compression controls and GetCompressedFileSize. */
_Static_assert(W32_F_FSCTL == 25 && W32_F_COMPRESSED_SIZE == 26, "fx-ntfswrite round 4 file actions");
_Static_assert(W32_FSCTL_GET_COMPRESSION == 0x0009003cu && W32_FSCTL_SET_COMPRESSION == 0x0009c040u, "winioctl.h compression controls");
_Static_assert(W32_COMPRESSION_FORMAT_NONE == 0u && W32_COMPRESSION_FORMAT_DEFAULT == 1u && W32_COMPRESSION_FORMAT_LZNT1 == 2u,
               "COMPRESSION_FORMAT_* states");
_Static_assert(W32_DISK_DIRECTORY == 1u, "fx-is5hl disk directory validation flag");
/* fx-scrun: the API a W32_F_STAT on a handle serves (file-fail records only). */
_Static_assert(W32_STAT_INFORMATION == 0u, "fx-scrun GetFileInformationByHandle");
_Static_assert(W32_STAT_SIZE == 1u, "fx-scrun GetFileSize");
_Static_assert(W32_STAT_TYPE == 2u, "fx-scrun GetFileType");
_Static_assert(W32_STAT_DEVICE == 3u, "fx-scrun DeviceIoControl");
_Static_assert(W32_STAT_FINAL_PATH == 4u, "fx-scrun GetFinalPathNameByHandle");
_Static_assert(W32_STAT_COPY == 5u, "fx-scrun CopyFile source");
_Static_assert(W32_STAT_NATIVE == 6u, "fx-scrun NtQueryInformationFile");
_Static_assert(W32_STAT_TIME == 7u, "fx-scrun GetFileTime");
_Static_assert(COM_CLEAR_ERRORS == 0x434f0107u, "fx-hlutils COM error acknowledgement");
_Static_assert(W32_S_JOYSTICK == 16, "fx-hlutils read-only joystick action");
_Static_assert(W32_S_EXIT_THREADS == 17 && W32_EXIT_THREADS_MS == 250u, "fx-exitproc ExitProcess terminates the other threads");
/* fx-peimage round 2: SetErrorMode/GetErrorMode, kept by the kernel. */
_Static_assert(W32_S_ERROR_MODE == 18 && W32_ERROR_MODE_BITS == 0x8007u, "fx-peimage round 2 W32_S_ERROR_MODE");
_Static_assert(W32_S_PROCESS_INFO == 20 && W32_S_THREAD_HIDE == 21, "XP read-only process info and thread hide actions");
_Static_assert(W32_S_THREAD_BACKGROUND == 22, "USER background worker registration");
_Static_assert(W32_S_HANDLES == 23 && W32_HANDLES_MAX == 262144u, "fx-w32user handle rows of NtQuerySystemInformation 16/64");
_Static_assert(sizeof(struct ciuki_w32_handle_entry) == 20 && _Alignof(struct ciuki_w32_handle_entry) == 4 &&
               __builtin_offsetof(struct ciuki_w32_handle_entry, pid) == 0 &&
               __builtin_offsetof(struct ciuki_w32_handle_entry, handle) == 4 &&
               __builtin_offsetof(struct ciuki_w32_handle_entry, type) == 8 &&
               __builtin_offsetof(struct ciuki_w32_handle_entry, access) == 12 &&
               __builtin_offsetof(struct ciuki_w32_handle_entry, attributes) == 16, "fx-w32user W32_S_HANDLES row");
_Static_assert(W32_S_PROCESS_BASIC == 19, "fx-safedisc round 11 process basic information");
_Static_assert(W32_S_YIELD == 6 && W32_S_YIELD_PROCESS == 1u, "fx-scperf round 2 PeekMessage yields within its process");
_Static_assert(sizeof(((struct ciuki_credential *)0)->groups)/sizeof(uint32_t)==8,"security groups extent");
_Static_assert(sizeof(((struct ciuki_security_profile *)0)->path)==64,"security profile extent");
_Static_assert(sizeof(((struct ciuki_security_args *)0)->reserved)/sizeof(uint32_t)==2,"security reserved extent");
#include "../../sdk/win32/include/w32/gl_extensions.h"
_Static_assert(GL_TEXTURE_COMPRESSION_HINT_ARB == 0x84efu,
               "f7-08 GL_TEXTURE_COMPRESSION_HINT_ARB");
#include "../../sdk/win32/include/w32/screen_saver.h"
_Static_assert(SC_SCREENSAVE==0xf140u,"G10 SC_SCREENSAVE");
_Static_assert(SC_MONITORPOWER==0xf170u,"G10 SC_MONITORPOWER");
_Static_assert(SPI_GETSCREENSAVETIMEOUT==0xeu,"G10 SPI_GETSCREENSAVETIMEOUT");
_Static_assert(SPI_SETSCREENSAVETIMEOUT==0xfu,"G10 SPI_SETSCREENSAVETIMEOUT");
_Static_assert(SPI_GETSCREENSAVEACTIVE==0x10u,"G10 SPI_GETSCREENSAVEACTIVE");
_Static_assert(SPI_SETSCREENSAVEACTIVE==0x11u,"G10 SPI_SETSCREENSAVEACTIVE");
_Static_assert(SPI_SETSCREENSAVERRUNNING==0x61u,"G10 SPI_SETSCREENSAVERRUNNING");
_Static_assert(SPI_GETSCREENSAVERRUNNING==0x72u,"G10 SPI_GETSCREENSAVERRUNNING");
_Static_assert(SPI_GETSCREENSAVESECURE==0x76u,"G10 SPI_GETSCREENSAVESECURE");
_Static_assert(SPI_SETSCREENSAVESECURE==0x77u,"G10 SPI_SETSCREENSAVESECURE");

#include "../../sdk/win32/include/w32/clipboard_formats.h"
_Static_assert(CF_OWNERDISPLAY==0x80u,"G5b CF_OWNERDISPLAY");
_Static_assert(CF_DSPTEXT==0x81u,"G5b CF_DSPTEXT");
_Static_assert(CF_DSPBITMAP==0x82u,"G5b CF_DSPBITMAP");
_Static_assert(CF_DSPMETAFILEPICT==0x83u,"G5b CF_DSPMETAFILEPICT");
_Static_assert(CF_DSPENHMETAFILE==0x8eu,"G5b CF_DSPENHMETAFILE");
_Static_assert(WM_PAINTCLIPBOARD==0x309u,"G5b WM_PAINTCLIPBOARD");
_Static_assert(WM_VSCROLLCLIPBOARD==0x30au,"G5b WM_VSCROLLCLIPBOARD");
_Static_assert(WM_SIZECLIPBOARD==0x30bu,"G5b WM_SIZECLIPBOARD");
_Static_assert(WM_ASKCBFORMATNAME==0x30cu,"G5b WM_ASKCBFORMATNAME");
_Static_assert(WM_HSCROLLCLIPBOARD==0x30eu,"G5b WM_HSCROLLCLIPBOARD");
/* fx-w32console: independently fixed Win32 records and constants. */
#include "../../sdk/win32/include/w32/console.h"
_Static_assert(sizeof(COORD)==4,"fx-w32console COORD size");
_Static_assert(_Alignof(COORD)==2,"fx-w32console COORD alignment");
_Static_assert(__builtin_offsetof(COORD,X)==0,"fx-w32console COORD.X");
_Static_assert(__builtin_offsetof(COORD,Y)==2,"fx-w32console COORD.Y");
_Static_assert(sizeof(SMALL_RECT)==8,"fx-w32console SMALL_RECT size");
_Static_assert(_Alignof(SMALL_RECT)==2,"fx-w32console SMALL_RECT alignment");
_Static_assert(__builtin_offsetof(SMALL_RECT,Left)==0,"fx-w32console SMALL_RECT.Left");
_Static_assert(__builtin_offsetof(SMALL_RECT,Top)==2,"fx-w32console SMALL_RECT.Top");
_Static_assert(__builtin_offsetof(SMALL_RECT,Right)==4,"fx-w32console SMALL_RECT.Right");
_Static_assert(__builtin_offsetof(SMALL_RECT,Bottom)==6,"fx-w32console SMALL_RECT.Bottom");
_Static_assert(sizeof(CHAR_INFO)==4,"fx-w32console CHAR_INFO size");
_Static_assert(_Alignof(CHAR_INFO)==2,"fx-w32console CHAR_INFO alignment");
_Static_assert(__builtin_offsetof(CHAR_INFO,Char)==0,"fx-w32console CHAR_INFO.Char");
_Static_assert(__builtin_offsetof(CHAR_INFO,Char.UnicodeChar)==0,"fx-w32console CHAR_INFO.Char.UnicodeChar");
_Static_assert(__builtin_offsetof(CHAR_INFO,Char.AsciiChar)==0,"fx-w32console CHAR_INFO.Char.AsciiChar");
_Static_assert(__builtin_offsetof(CHAR_INFO,Attributes)==2,"fx-w32console CHAR_INFO.Attributes");
_Static_assert(sizeof(KEY_EVENT_RECORD)==16,"fx-w32console KEY_EVENT_RECORD size");
_Static_assert(_Alignof(KEY_EVENT_RECORD)==4,"fx-w32console KEY_EVENT_RECORD alignment");
_Static_assert(__builtin_offsetof(KEY_EVENT_RECORD,bKeyDown)==0,"fx-w32console KEY_EVENT_RECORD.bKeyDown");
_Static_assert(__builtin_offsetof(KEY_EVENT_RECORD,wRepeatCount)==4,"fx-w32console KEY_EVENT_RECORD.wRepeatCount");
_Static_assert(__builtin_offsetof(KEY_EVENT_RECORD,wVirtualKeyCode)==6,"fx-w32console KEY_EVENT_RECORD.wVirtualKeyCode");
_Static_assert(__builtin_offsetof(KEY_EVENT_RECORD,wVirtualScanCode)==8,"fx-w32console KEY_EVENT_RECORD.wVirtualScanCode");
_Static_assert(__builtin_offsetof(KEY_EVENT_RECORD,uChar)==10,"fx-w32console KEY_EVENT_RECORD.uChar");
_Static_assert(__builtin_offsetof(KEY_EVENT_RECORD,uChar.UnicodeChar)==10,"fx-w32console KEY_EVENT_RECORD.uChar.UnicodeChar");
_Static_assert(__builtin_offsetof(KEY_EVENT_RECORD,uChar.AsciiChar)==10,"fx-w32console KEY_EVENT_RECORD.uChar.AsciiChar");
_Static_assert(__builtin_offsetof(KEY_EVENT_RECORD,dwControlKeyState)==12,"fx-w32console KEY_EVENT_RECORD.dwControlKeyState");
_Static_assert(sizeof(INPUT_RECORD)==20,"fx-w32console INPUT_RECORD size");
_Static_assert(_Alignof(INPUT_RECORD)==4,"fx-w32console INPUT_RECORD alignment");
_Static_assert(__builtin_offsetof(INPUT_RECORD,EventType)==0,"fx-w32console INPUT_RECORD.EventType");
_Static_assert(__builtin_offsetof(INPUT_RECORD,Event)==4,"fx-w32console INPUT_RECORD.Event");
_Static_assert(__builtin_offsetof(INPUT_RECORD,Event.KeyEvent)==4,"fx-w32console INPUT_RECORD.Event.KeyEvent");
_Static_assert(__builtin_offsetof(INPUT_RECORD,Event.reserved)==4,"fx-w32console INPUT_RECORD.Event.reserved");
_Static_assert(sizeof(CONSOLE_SCREEN_BUFFER_INFO)==22,"fx-w32console CONSOLE_SCREEN_BUFFER_INFO size");
_Static_assert(_Alignof(CONSOLE_SCREEN_BUFFER_INFO)==2,"fx-w32console CONSOLE_SCREEN_BUFFER_INFO alignment");
_Static_assert(__builtin_offsetof(CONSOLE_SCREEN_BUFFER_INFO,dwSize)==0,"fx-w32console CONSOLE_SCREEN_BUFFER_INFO.dwSize");
_Static_assert(__builtin_offsetof(CONSOLE_SCREEN_BUFFER_INFO,dwCursorPosition)==4,"fx-w32console CONSOLE_SCREEN_BUFFER_INFO.dwCursorPosition");
_Static_assert(__builtin_offsetof(CONSOLE_SCREEN_BUFFER_INFO,wAttributes)==8,"fx-w32console CONSOLE_SCREEN_BUFFER_INFO.wAttributes");
_Static_assert(__builtin_offsetof(CONSOLE_SCREEN_BUFFER_INFO,srWindow)==10,"fx-w32console CONSOLE_SCREEN_BUFFER_INFO.srWindow");
_Static_assert(__builtin_offsetof(CONSOLE_SCREEN_BUFFER_INFO,dwMaximumWindowSize)==18,"fx-w32console CONSOLE_SCREEN_BUFFER_INFO.dwMaximumWindowSize");
_Static_assert(sizeof(CONSOLE_CURSOR_INFO)==8,"fx-w32console CONSOLE_CURSOR_INFO size");
_Static_assert(_Alignof(CONSOLE_CURSOR_INFO)==4,"fx-w32console CONSOLE_CURSOR_INFO alignment");
_Static_assert(__builtin_offsetof(CONSOLE_CURSOR_INFO,dwSize)==0,"fx-w32console CONSOLE_CURSOR_INFO.dwSize");
_Static_assert(__builtin_offsetof(CONSOLE_CURSOR_INFO,bVisible)==4,"fx-w32console CONSOLE_CURSOR_INFO.bVisible");
_Static_assert(STD_INPUT_HANDLE==0xfffffff6u,"fx-w32console STD_INPUT_HANDLE");
_Static_assert(STD_OUTPUT_HANDLE==0xfffffff5u,"fx-w32console STD_OUTPUT_HANDLE");
_Static_assert(STD_ERROR_HANDLE==0xfffffff4u,"fx-w32console STD_ERROR_HANDLE");
_Static_assert(ATTACH_PARENT_PROCESS==0xffffffffu,"fx-w32console ATTACH_PARENT_PROCESS");
_Static_assert(ENABLE_PROCESSED_INPUT==1u,"fx-w32console ENABLE_PROCESSED_INPUT");
_Static_assert(ENABLE_LINE_INPUT==2u,"fx-w32console ENABLE_LINE_INPUT");
_Static_assert(ENABLE_ECHO_INPUT==4u,"fx-w32console ENABLE_ECHO_INPUT");
_Static_assert(ENABLE_WINDOW_INPUT==8u,"fx-w32console ENABLE_WINDOW_INPUT");
_Static_assert(ENABLE_MOUSE_INPUT==16u,"fx-w32console ENABLE_MOUSE_INPUT");
_Static_assert(ENABLE_INSERT_MODE==32u,"fx-w32console ENABLE_INSERT_MODE");
_Static_assert(ENABLE_QUICK_EDIT_MODE==64u,"fx-w32console ENABLE_QUICK_EDIT_MODE");
_Static_assert(ENABLE_EXTENDED_FLAGS==128u,"fx-w32console ENABLE_EXTENDED_FLAGS");
_Static_assert(ENABLE_PROCESSED_OUTPUT==1u,"fx-w32console ENABLE_PROCESSED_OUTPUT");
_Static_assert(ENABLE_WRAP_AT_EOL_OUTPUT==2u,"fx-w32console ENABLE_WRAP_AT_EOL_OUTPUT");
_Static_assert(KEY_EVENT==1u,"fx-w32console KEY_EVENT");
_Static_assert(CTRL_C_EVENT==0u,"fx-w32console CTRL_C_EVENT");
_Static_assert(CTRL_BREAK_EVENT==1u,"fx-w32console CTRL_BREAK_EVENT");
_Static_assert(CTRL_CLOSE_EVENT==2u,"fx-w32console CTRL_CLOSE_EVENT");
#include "../../apps/desktop/protocol.h"
_Static_assert(DESK_V3_DESKTOP==32u,"Web desktop style ABI");
_Static_assert(DESK_V3_STYLES==8388159u,"desktop style mask ABI including system-modal errors and the Win32 FIXED/NOMINBOX/NOMAXBOX caption bits (lead 2026-12-10)");
_Static_assert(DESK_V3_BORDER==512u,"fx-bc-w32q round 6 WS_BORDER captionless frame");
_Static_assert(DESK_V3_DLGFRAME==1024u,"fx-bc-w32q round 6 WS_DLGFRAME captionless frame");
_Static_assert(DESK_V3_NOTASK==2048u,"fx-bc-w32q round 6 tool pop-up off the taskbar");
_Static_assert(CIUKI_SYSTEM_SETTING_DOS_CONFIG==7u,"physical DOS CONFIG setting");
_Static_assert(CIUKI_SYSTEM_SETTING_DOS_AUTOEXEC==8u,"physical DOS AUTOEXEC setting");
_Static_assert(CIUKI_SYSTEM_SETTING_DOS_BOOT==9u,"physical DOS boot setting");
_Static_assert(DESK_PLACEMENT_MINOR==2u,"desktop placement minor");
_Static_assert(sizeof(((struct desk_packet *)0)->profile_key)==97,"DOS original profile key extent");
_Static_assert(__builtin_offsetof(struct desk_packet,profile_key)==__builtin_offsetof(struct desk_packet,touchpad)+sizeof(struct ciuki_touchpad_settings),"DOS original profile key appended");
_Static_assert(sizeof(((struct desk_packet *)0)->startup_directory)==97,"DOS physical Start in extent");
_Static_assert(__builtin_offsetof(struct desk_packet,startup_directory)==__builtin_offsetof(struct desk_packet,profile_key)+97,"DOS physical Start in appended");
_Static_assert(__builtin_offsetof(struct desk_packet,placement)==__builtin_offsetof(struct desk_packet,profile_key)+196,"decoded placement alignment");
_Static_assert(__builtin_offsetof(struct desk_packet,placement_version)==__builtin_offsetof(struct desk_packet,placement)+20,"decoded placement version");
_Static_assert(CIUKI_DESKTOP_PLACEMENT_VERSION==1u,"placement version");
_Static_assert(CIUKI_DESKTOP_MINIMIZED==1u,"placement minimized");
_Static_assert(CIUKI_DESKTOP_MAXIMIZED==2u,"placement maximized");
_Static_assert(CIUKI_DESKTOP_SHOW_FLAGS==3u,"placement show mask");
_Static_assert(sizeof(struct ciuki_desktop_placement)==20,"placement size");
_Static_assert(_Alignof(struct ciuki_desktop_placement)==4,"placement alignment");
_Static_assert(__builtin_offsetof(struct ciuki_desktop_placement,x)==0,"placement x");
_Static_assert(__builtin_offsetof(struct ciuki_desktop_placement,y)==4,"placement y");
_Static_assert(__builtin_offsetof(struct ciuki_desktop_placement,normal_x)==8,"placement normal x");
_Static_assert(__builtin_offsetof(struct ciuki_desktop_placement,normal_y)==12,"placement normal y");
_Static_assert(__builtin_offsetof(struct ciuki_desktop_placement,show)==16,"placement show");

_Static_assert(DESK_FOLDER_PATH == 97, "fx-shell-gaps1 folder identity wire ID");
_Static_assert(DESK_FOLDER_OPEN == 98, "fx-shell-gaps1 folder open wire ID");
_Static_assert(DESK_V3_CURSOR_FILE == 102u, "fx-cursors bounded cursor file transport");
_Static_assert(DESK_V3_CREATE_STATE_VERSION == 1u, "fx-hiddencreate initial-state tail version");
_Static_assert(DESK_V3_TRACK_OUTLINE == 117u, "fx-revfix-w98 top-level tracking preview opcode");
_Static_assert(DESK_V3_ABOUT_CLOSED == 119u, "fx-aboutui round 4 ShellAbout closed notification opcode (118 is DESK_SCROLL of another lane)");
_Static_assert(DESK_V3_ICON_ABOUT == 256u, "fx-aboutui ShellAbout one-shot icon flag of the DESK_V3_WINDOW_ICON size field");
#include "../../sdk/win32/include/w32/window_handles.h"
_Static_assert((uintptr_t)HWND_MESSAGE == (uintptr_t)(intptr_t)-3, "fx-hiddencreate HWND_MESSAGE");
_Static_assert(DESK_V3_LEASE_CARRIER == 2u, "fx-q3hang CDS carrier lease action");
_Static_assert(DESK_V3_LEASE_BORROW == 3u, "CDS borrower association action");
/* fx-alttab: a LEASE request (action 1 or 2) may add KEEP_WINDOW (DDSCL_NOWINDOWCHANGES); the action is the low two bits. */
_Static_assert(DESK_V3_LEASE_KEEP_WINDOW == 4u, "fx-alttab LEASE request keep-window bit");
_Static_assert(DESK_V3_LEASE_CDS == 8u, "independent CDS request origin bit");
_Static_assert(DESK_V3_LEASE_RESTORE == 16u, "explicit CDS registry restore without grace");
_Static_assert((DESK_V3_LEASE_RESTORE & (DESK_V3_LEASE_ACTION|DESK_V3_LEASE_CDS|DESK_V3_LEASE_KEEP_WINDOW)) == 0,
               "registry restore is distinct from replacement flags");
_Static_assert((DESK_V3_LEASE_CDS & (DESK_V3_LEASE_ACTION|DESK_V3_LEASE_KEEP_WINDOW)) == 0,
               "independent CDS origin outside action and keep-window fields");
_Static_assert(DESK_V3_LEASE_ACTION == 3u, "fx-alttab LEASE request action mask");
_Static_assert((DESK_V3_LEASE_KEEP_WINDOW & DESK_V3_LEASE_ACTION) == 0 && (DESK_V3_LEASE_CARRIER & ~DESK_V3_LEASE_ACTION) == 0,
               "fx-alttab keep-window bit outside the action field");
/* fx-areashots: the AREATEST operations of the desktop protocol (installed as ciuki/desktop.h). MENU_SHOW is the next
 * operation after INPUT; DESK_AT_WINDOW's reply grew from five words to nine (the window's screenshot rectangle), then to twelve (fx-areafix1:
 * ms since the last non-caret frame, caret blinks, the PING's wait). */
_Static_assert(DESK_AREATEST == 120u && DESK_AREATEST_RESULT == 121u, "fx-area-selftest AREATEST message numbers");
_Static_assert(DESK_AT_STATS == 1u && DESK_AT_MENU == 2u && DESK_AT_FRAMES == 3u && DESK_AT_WINDOW == 4u, "fx-area-selftest AREATEST operations 1-4");
_Static_assert(DESK_AT_KEY == 5u && DESK_AT_STANDBY == 6u && DESK_AT_INPUT == 7u, "fx-area-selftest AREATEST operations 5-7");
_Static_assert(DESK_AT_MENU_SHOW == 8u, "fx-areashots AREATEST operation 8: show a Start menu level");
_Static_assert(DESK_AT_END_TASK_DIALOG == 9u, "fx-q3stab AREATEST operation 9: the open End Task dialog (the next after MENU_SHOW)");
_Static_assert(DESK_AT_END_TASK_DIALOG == 9u && DESK_AT_DESKTOP == 10u, "fx-t23verify AREATEST DESKTOP follows END_TASK_DIALOG");
_Static_assert(DESK_AT_POINTER == 11u, "fx-cxrtstnw pointer input operation");
_Static_assert(DESK_AT_TARGET == 12u, "fx-cxrtstnw pointer geometry operation");
_Static_assert(DESK_AT_OBSERVE == 13u, "fx-cxrtstnw read-only shell observation operation");
_Static_assert(DESK_AT_RELOAD == 14u, "fx-cxrtstnw normal settings reload operation");
_Static_assert(DESK_AT_SCOPE == 15u, "fx-cxrtstnw own-window arrangement scope operation");
_Static_assert(DESK_AT_TERMINATE == 16u, "fx-hlaccel authenticated forced process cleanup opcode");
_Static_assert(DESK_AT_LAST == 16u, "fx-hlaccel area operation range includes forced cleanup");
_Static_assert(DESK_AT_HANG_NOT_RESPONDING == 1u && DESK_AT_HANG_DOS == 2u, "fx-q3stab AREATEST END_TASK_DIALOG kinds");
_Static_assert(DESK_AT_END_TASK_BYTES == 44u, "fx-q3stab AREATEST END_TASK_DIALOG payload: eleven u32 words");
_Static_assert(DESK_AT_WINDOW_UNRESPONSIVE == 1u && DESK_AT_WINDOW_MINIMIZED == 2u && DESK_AT_WINDOW_CLOSING == 4u && DESK_AT_WINDOW_FOCUSED == 8u, "AREATEST window flags");
_Static_assert(DESK_AT_WINDOW_MAXIMIZED == 16u, "fx-cxrtw32dos maximized observation flag");
_Static_assert(DESK_AT_WINDOW_TOPMOST == 32u, "fx-cxrtw32dos topmost observation flag");
_Static_assert(DESK_AT_WINDOW_BLOCKED == 64u, "fx-cxrtw32dos modal blocking observation flag");
_Static_assert(DESK_AT_WINDOW_HIDDEN == 128u, "fx-q3tab hidden-by-its-program observation flag");
_Static_assert(DESK_AT_WINDOW_RESIDENT == 256u, "fx-areafix resident-host window observation flag");
_Static_assert(DESK_AT_INPUT_CONSUMED == 1u, "fx-areafix INPUT reply: the event was the display's wake");
_Static_assert(DESK_WINDOW_UNRESPONSIVE == 1u && DESK_WINDOW_MINIMIZED == 2u && DESK_WINDOW_FOCUSED == 4u &&
               DESK_WINDOW_INTERNAL == 8u && DESK_WINDOW_CLOSING == 16u, "f2-33 WINDOW_INFO row flags");
_Static_assert(DESK_WINDOW_HIDDEN == 32u && DESK_WINDOW_FLAGS == 63u, "fx-q3tab WINDOW_INFO hidden flag");
/* fx-q3resp: ciuki/desktop.h is installed from the desktop protocol header.
 * No kernel syscall record changes; each added decoded field is checked. */
_Static_assert(DESK_APPEARANCE_PARTS==4u,"Beta appearance parts");
_Static_assert(AUDIO_SET_PRODUCER_TARGET!=AUDIO_NOTIFY_SOUND,"Beta audio operations distinct");
_Static_assert(CIUKI_RECOVERY_COMPONENT!=CIUKI_RECOVERY_FONT,"Beta recovery operations distinct");
_Static_assert(DESK_APPEARANCE_PART_BYTES==88u,"fx-q3resp appearance part extent");
_Static_assert(DESK_INPUT_APPEARANCE==4u,"fx-q3resp appearance snapshot negotiation");
_Static_assert(DESK_INPUT_THREAD_LAYOUT==16u,"fx-kbdlayout window-scoped session locale flag");
_Static_assert(sizeof(((struct desk_packet *)0)->appearance)==88u,"fx-q3resp appearance bytes");
_Static_assert(__builtin_offsetof(struct desk_packet,appearance)==__builtin_offsetof(struct desk_packet,input_settings)+DESK_INPUT_VALUES*4u,"fx-q3resp appearance offset");
_Static_assert(__builtin_offsetof(struct desk_packet,appearance_serial)==((__builtin_offsetof(struct desk_packet,appearance)+91u)&~3u),"fx-q3resp appearance serial offset");
_Static_assert(sizeof(((struct desk_packet *)0)->appearance_serial)==4u,"fx-q3resp appearance serial width");
_Static_assert(__builtin_offsetof(struct desk_packet,appearance_part)==__builtin_offsetof(struct desk_packet,appearance_serial)+4u,"fx-q3resp appearance part offset");
_Static_assert(sizeof(((struct desk_packet *)0)->appearance_part)==4u,"fx-q3resp appearance part width");
_Static_assert(16u+DESK_INPUT_V2_VALUES*4u+16u+DESK_APPEARANCE_PART_BYTES==256u && CIUKI_MESSAGE_PAYLOAD_MAX==256u,"fx-gaps-a extended snapshot (34 values) fits channel exactly");
/* fx-gaps-a: literal SDK protocol constants and the appended event tuple. */
_Static_assert(DESK_INPUT_LEGACY_VALUES==21u,"fx-gaps-a DESK_INPUT_LEGACY_VALUES");
_Static_assert(DESK_INPUT_MOUSE==64u,"fx-mouseaccel opt-in flag");
_Static_assert(DESK_INPUT_V2_VALUES==34u,"fx-mouseaccel bounded appearance input values");
_Static_assert(DESK_INPUT_MOUSE_THRESHOLD1==35u && DESK_INPUT_MOUSE_THRESHOLD2==36u && DESK_INPUT_MOUSE_ACCELERATION==37u,"fx-mouseaccel append-only input keys");
_Static_assert(DESK_INPUT_VALUES==37u,"fx-gaps-a DESK_INPUT_VALUES");
_Static_assert(DESK_INPUT_ACCESS==8u,"fx-gaps-a DESK_INPUT_ACCESS");
_Static_assert(DESK_INPUT_STICKY==22u,"fx-gaps-a DESK_INPUT_STICKY");
_Static_assert(DESK_INPUT_FILTER==23u,"fx-gaps-a DESK_INPUT_FILTER");
_Static_assert(DESK_INPUT_FILTER_WAIT==24u,"fx-gaps-a DESK_INPUT_FILTER_WAIT");
_Static_assert(DESK_INPUT_FILTER_DELAY==25u,"fx-gaps-a DESK_INPUT_FILTER_DELAY");
_Static_assert(DESK_INPUT_FILTER_REPEAT==26u,"fx-gaps-a DESK_INPUT_FILTER_REPEAT");
_Static_assert(DESK_INPUT_FILTER_BOUNCE==27u,"fx-gaps-a DESK_INPUT_FILTER_BOUNCE");
_Static_assert(DESK_INPUT_ACCESS_TOGGLE==28u,"fx-gaps-a DESK_INPUT_ACCESS_TOGGLE");
_Static_assert(DESK_INPUT_MOUSE_KEYS==29u,"fx-gaps-a DESK_INPUT_MOUSE_KEYS");
_Static_assert(DESK_INPUT_MOUSE_MAX==30u,"fx-gaps-a DESK_INPUT_MOUSE_MAX");
_Static_assert(DESK_INPUT_MOUSE_TIME==31u,"fx-gaps-a DESK_INPUT_MOUSE_TIME");
_Static_assert(DESK_INPUT_MOUSE_CTRL==32u,"fx-gaps-a DESK_INPUT_MOUSE_CTRL");
_Static_assert(DESK_INPUT_TIMEOUT==33u,"fx-gaps-a DESK_INPUT_TIMEOUT");
_Static_assert(DESK_INPUT_TIMEOUT_MS==34u,"fx-gaps-a DESK_INPUT_TIMEOUT_MS");
_Static_assert(DESK_ACCESS_SUBSCRIBE==113u,"fx-gaps-a DESK_ACCESS_SUBSCRIBE");
_Static_assert(DESK_ACCESS_PUBLISH==114u,"fx-gaps-a DESK_ACCESS_PUBLISH");
_Static_assert(DESK_ACCESS_EVENT==115u,"fx-gaps-a DESK_ACCESS_EVENT");
_Static_assert(DESK_ACCESS_LISTENERS==130u,"fx-t23logs X1 DESK_ACCESS_LISTENERS (server to client, listening u32)");
_Static_assert(DESK_V3_THREAD_EVENT==136u,"desktop attached input event opcode");
/* fx-w32resize: the Win32 move/size loop the desktop tracks (next opcode after DESK_V3_THREAD_EVENT 136). */
_Static_assert(DESK_V3_SIZEMOVE==137u,"fx-w32resize move/size loop opcode");
_Static_assert(DESK_SIZEMOVE_BEGIN==1u,"fx-w32resize DESK_V3_SIZEMOVE phase BEGIN (desktop to client)");
_Static_assert(DESK_SIZEMOVE_END==2u,"fx-w32resize DESK_V3_SIZEMOVE phase END (desktop to client)");
_Static_assert(DESK_SIZEMOVE_ACK==3u,"fx-w32resize DESK_V3_SIZEMOVE phase ACK (client to desktop)");
_Static_assert(DESK_SIZEMOVE_FULL==1u,"fx-w32resize flag: show window contents while dragging");
_Static_assert(DESK_SIZEMOVE_KEYBOARD==2u,"fx-w32resize flag: started from the keyboard");
_Static_assert(DESK_SIZEMOVE_CANCELLED==4u,"fx-w32resize flag (END): cancelled with Esc");
_Static_assert(DESK_V3_THREAD_INPUT==135u,"desktop input attachment opcode");
_Static_assert(DESK_V3_FOREGROUND==131u && DESK_V3_WINDOW_AT==132u,"fx-xprocwin round 2 desktop opcodes (foreground lock, WindowFromPoint)");
_Static_assert(DESK_FG_LOCK==1u && DESK_FG_UNLOCK==2u && DESK_FG_ALLOW==3u && DESK_FG_SET_TIMEOUT==4u && DESK_FG_SET_FLASH==5u &&
               DESK_FG_QUERY==6u && DESK_FG_FOR==7u,"fx-xprocwin round 2 DESK_V3_FOREGROUND actions (LSFW_LOCK 1, LSFW_UNLOCK 2)");
_Static_assert(DESK_FG_MENU==8u,"fx-xprocwin round 3 DESK_V3_FOREGROUND menu-mode notice (No menus are active)");
_Static_assert(DESK_FG_MAY==9u,"fx-hlreturn round 3 DESK_V3_FOREGROUND may-activate query (a hidden window before it is shown)");
/* fx-xprocwin round 4: USER frames captioned windows as the desktop does (appearance.h ap_caption_frame), so
 * round 3's fixed DESK_V3_WIN32_BORDER/_CAPTION are gone; the INPUT_STATE flag says the record's caption is the
 * skin's band, the ACTIVATE bit makes a SetActiveWindow refusal quiet. */
_Static_assert(DESK_INPUT_SKIN_CAPTION==32u && !(DESK_INPUT_SKIN_CAPTION&(3u|DESK_INPUT_APPEARANCE|DESK_INPUT_ACCESS|DESK_INPUT_THREAD_LAYOUT)),
               "fx-xprocwin round 4 DESK_INPUT_STATE skin caption flag");
_Static_assert(DESK_V3_ACTIVATE_QUIET==2u,"fx-xprocwin round 4 DESK_V3_ACTIVATE quiet bit (SetActiveWindow)");
_Static_assert(DESK_V3_PLACE_MODE==4u,"fx-hlreturn round 6 DESK_V3_PLACE state 0 shown for its display mode");
/* fx-xprocwin round 5: a Win32 program's SystemParametersInfo appearance write goes to the desktop
 * (appearance_spi.h): 134 is the next opcode after fx-mail's DESK_URL_OPEN 133; one record field per line. */
#include "../../apps/desktop/appearance_spi.h"
_Static_assert(DESK_APPEARANCE_SPI==134u && DESK_APPEARANCE_SPI_BYTES==56u && AP_SPI_BYTES==56u,"fx-xprocwin round 5 DESK_APPEARANCE_SPI");
_Static_assert(AP_SPI_SIZES==9 && AP_SPI_FONTS==5 && AP_SPI_FACE_PROPORTIONAL==1 && AP_SPI_FACE_FIXED==2,"fx-xprocwin round 5 write fields");
_Static_assert(AP_SPI_BORDER==0 && AP_SPI_SCROLL==1 && AP_SPI_TITLE==2 && AP_SPI_SMALL_TITLE==3 && AP_SPI_MENU==4,"fx-xprocwin round 5 sizes");
_Static_assert(AP_SPI_SCROLL_HEIGHT==5 && AP_SPI_CAPTION_WIDTH==6 && AP_SPI_SMALL_WIDTH==7 && AP_SPI_MENU_WIDTH==8,"fx-xprocwin round 5 widths");
_Static_assert(AP_SPI_EFFECTS==30u && AP_SPI_FONT_FACE(4)==0x1000u,"fx-xprocwin round 5 effect and face masks");
_Static_assert(__builtin_offsetof(struct ap_spi,flags)==0,"ap_spi.flags");
_Static_assert(__builtin_offsetof(struct ap_spi,action)==4,"ap_spi.action");
_Static_assert(__builtin_offsetof(struct ap_spi,effect_mask)==8,"ap_spi.effect_mask");
_Static_assert(__builtin_offsetof(struct ap_spi,effects)==12,"ap_spi.effects");
_Static_assert(__builtin_offsetof(struct ap_spi,size_mask)==16,"ap_spi.size_mask");
_Static_assert(__builtin_offsetof(struct ap_spi,font_mask)==20,"ap_spi.font_mask");
_Static_assert(__builtin_offsetof(struct ap_spi,size)==24,"ap_spi.size");
_Static_assert(__builtin_offsetof(struct ap_spi,font)==33,"ap_spi.font");
_Static_assert(sizeof(struct ap_spi_font)==3 && sizeof(struct ap_spi)==48,"ap_spi extent (host form; the wire is AP_SPI_BYTES)");
/* fx-xprocwin round 6 (lead decision 4): the appearance record's text (desktop.cfg and the DESK_INPUT_STATE parts)
 * marks the current units (title and menu as iCaptionHeight/iMenuHeight) in the effects word, above every effect
 * bit; DESK_INPUT_SKIN_CAPTION is now set on every snapshot. */
_Static_assert(AP_RECORD_UNITS==0x8000u && !(AP_RECORD_UNITS&31u) && AP_NO_WINDOW_ANIMATION==16,"fx-xprocwin round 6 record units mark");
_Static_assert(sizeof(((struct desk_packet *)0)->access_event)==28,"fx-gaps-a event tuple extent");
_Static_assert(__builtin_offsetof(struct desk_packet,access_event)==__builtin_offsetof(struct desk_packet,owned)+4,"fx-gaps-a event tuple appended");
#include "../../apps/desktop/settings_catalog.h"
_Static_assert(DESK_CLIP_DISPLAY==11 && DESK_CLIP_DISPLAY_REPLY==12 && DESK_CLIP_DISPLAY_EVENT==5,"G5b owner-display wire IDs");
#include "../../apps/libdeskui/deskui.h"
/* fx-gaps-a public native edit limit, list infotip hook and row identity. */
_Static_assert(sizeof(((struct du_widget *)0)->text_limit)==sizeof(size_t),"edit text limit width");
_Static_assert(sizeof(((struct du_ui *)0)->item_tip)==sizeof(void *),"list infotip callback width");
_Static_assert(sizeof(((struct du_ui *)0)->tip.row)==4,"list infotip row width");
_Static_assert(sizeof(((struct du_ui *)0)->tip.text)==256,"object infotip text extent");
#if defined(__i386__)
_Static_assert(__builtin_offsetof(struct desk_packet,access_event)==1868u,"fx-gaps-a decoded event tuple offset");
_Static_assert(sizeof(((struct du_ui *)0)->tip)==308u,"fx-gaps-a infotip state extent");
_Static_assert(__builtin_offsetof(struct du_widget,text_limit)==1580u,"fx-gaps-a du_widget.text_limit");
/* fx-bigfolders rounds 1-2: struct du_dialog (embedded in du_ui before item_tip) gained list_each, entry_capacity,
 * row_capacity and entry_names (16 bytes on i686): every later du_ui offset moved by 16; du_file_options and
 * du_folder_options gained list_each (4 bytes each). Recorded in round 4. */
_Static_assert(__builtin_offsetof(struct du_ui,item_tip)==272124u,"fx-gaps-a du_ui.item_tip");
_Static_assert(__builtin_offsetof(struct du_ui,tip.row)==272160u,"fx-gaps-a du_ui.tip.row");
_Static_assert(__builtin_offsetof(struct du_ui,tip.text)==272180u,"fx-gaps-a du_ui.tip.text");
#endif
/* fx-os-terminal2: temporary key wait is native toolkit state only. */
_Static_assert(sizeof(((struct du_ui *)0)->key_wait)==4,"fx-os-terminal2 du_ui.key_wait width");
#if defined(__i386__)
_Static_assert(__builtin_offsetof(struct du_ui,key_wait)==273516,"fx-os-terminal2 du_ui.key_wait offset");
_Static_assert(_Alignof(struct du_ui)==4,"fx-os-terminal2 du_ui alignment");
/* fx-bc-fm1: cascading submenu state appended after key_wait (native toolkit
 * only); round 2: a stack of DU_SUBMENU_DEPTH cascades of 16-byte records. */
_Static_assert(__builtin_offsetof(struct du_ui,submenu)==273520,"fx-bc-fm1 du_ui.submenu offset");
_Static_assert(__builtin_offsetof(struct du_ui,submenu_ctx)==273524,"fx-bc-fm1 du_ui.submenu_ctx offset");
_Static_assert(__builtin_offsetof(struct du_ui,cascade)==273528,"fx-bc-fm1 du_ui.cascade offset");
_Static_assert(sizeof(struct du_cascade)==16 && __builtin_offsetof(struct du_cascade,items)==0 && __builtin_offsetof(struct du_cascade,count)==4 &&
               __builtin_offsetof(struct du_cascade,parent)==8 && __builtin_offsetof(struct du_cascade,item)==12,"fx-bc-fm1 du_cascade layout");
_Static_assert(__builtin_offsetof(struct du_ui,cascades)==273784,"fx-bc-fm1 du_ui.cascades offset");
_Static_assert(__builtin_offsetof(struct du_ui,about_open)==274108,"fx-aboutui du_ui.about_open appended last");
/* fx-deskaccel round 3: du_scroll's translations, appended after about_open. */
_Static_assert(__builtin_offsetof(struct du_ui,scroll_notes)==274112,"fx-deskaccel du_ui.scroll_notes offset");
_Static_assert(__builtin_offsetof(struct du_ui,scroll_note_count)==274208,"fx-deskaccel du_ui.scroll_note_count offset");
_Static_assert(__builtin_offsetof(struct du_ui,scroll_note_lost)==274212,"fx-deskaccel du_ui.scroll_note_lost offset");
/* fx-nestdlg: the in-window caption flash (round 1) and the parked current
 * dialog of a refused one (round 2), appended after the scroll notes. */
_Static_assert(__builtin_offsetof(struct du_ui,dialog_flash)==274216,"fx-nestdlg du_ui.dialog_flash offset");
_Static_assert(__builtin_offsetof(struct du_ui,dialog_flash_due)==274220,"fx-nestdlg du_ui.dialog_flash_due offset");
_Static_assert(__builtin_offsetof(struct du_ui,dialog_parked)==274228,"fx-nestdlg round 2 du_ui.dialog_parked offset");
_Static_assert(__builtin_offsetof(struct du_ui,paint_hold)==274232,"fx-explorerperf round 4 du_ui.paint_hold appended after dialog_parked");
_Static_assert(__builtin_offsetof(struct du_ui,key_filter)==274240,"fx-explorerkeys du_ui.key_filter offset (after fx-explorerperf paint_hold)");
_Static_assert(__builtin_offsetof(struct du_ui,key_filter_ctx)==274244,"fx-explorerkeys du_ui.key_filter_ctx offset");
_Static_assert(sizeof(struct du_ui)==274268,"fx-bc-fm1 du_ui size (fx-resize: +1216, 100 embedded du_widget records gained span_set/span[4] (+1200; every du_ui offset after them moved by 1200), and design_width, design_height, sizable, zoomed appended; filesperf3: +800, 100 embedded du_widget records gained item_shown/item_ctx; fx-owned-dialogs: owned dialog window state; round 2: dialog stack, pop-ups; fx-aboutui; fx-deskaccel round 3: scroll notes; fx-nestdlg: caption flash, parked dialog; fx-ntfswrite round 4: +400, du_widget.tints; fx-explorerperf round 4: paint_hold; fx-explorerkeys: +8, application key filter)");
/* fx-resize (docs/validation/fx-resize.md): proportional edges appended to du_widget, the design size and the
 * sizable/maximised state appended to du_ui, the pending maximised state appended to du_window. */
_Static_assert(__builtin_offsetof(struct du_widget,span_set)==2656u,"fx-resize du_widget.span_set appended");
_Static_assert(__builtin_offsetof(struct du_widget,span)==2660u,"fx-resize du_widget.span appended");
_Static_assert(sizeof(struct du_widget)==2668u,"fx-resize du_widget size");
_Static_assert(__builtin_offsetof(struct du_ui,design_width)==274252u,"fx-resize du_ui.design_width appended");
_Static_assert(__builtin_offsetof(struct du_ui,design_height)==274256u,"fx-resize du_ui.design_height");
_Static_assert(__builtin_offsetof(struct du_ui,sizable)==274260u,"fx-resize du_ui.sizable");
_Static_assert(__builtin_offsetof(struct du_ui,zoomed)==274264u,"fx-resize du_ui.zoomed");
_Static_assert(__builtin_offsetof(struct du_window,request_zoomed)==10108u,"fx-resize du_window.request_zoomed appended");
_Static_assert(__builtin_offsetof(struct du_window,old_zoomed)==10112u,"fx-resize du_window.old_zoomed");
#endif
_Static_assert(sizeof(((struct du_widget *)0)->span_set)==4 && sizeof(((struct du_widget *)0)->span)==8,"fx-resize span widths");
_Static_assert(sizeof(((struct du_ui *)0)->design_width)==4 && sizeof(((struct du_ui *)0)->zoomed)==4,"fx-resize du_ui state widths");
_Static_assert(DU_SPAN_FULL==1000 && DU_AXIS_X==0 && DU_AXIS_Y==1,"fx-resize span constants");
_Static_assert(DU_AUTO_EDGE==24 && DU_AUTO_SCALE==1u && DU_AUTO_CLIENT==0,"fx-resize auto-anchor constants");
_Static_assert(DESK_CONFIGURE_COMMITTED==1u && DESK_CONFIGURE_MAXIMIZED==2u,"fx-resize resize proposal flags");
_Static_assert(sizeof(((struct du_ui *)0)->dialog_flash)==4 && sizeof(((struct du_ui *)0)->dialog_flash_due)==8,"fx-nestdlg caption flash state widths");
_Static_assert(sizeof(((struct du_ui *)0)->dialog_parked)==sizeof(void *),"fx-nestdlg round 2 parked dialog pointer width");
_Static_assert(__builtin_offsetof(struct du_ui,dialog_parked)>__builtin_offsetof(struct du_ui,dialog_flash_due),"fx-nestdlg round 2 dialog_parked appended after the caption flash");
_Static_assert(__builtin_offsetof(struct du_ui,key_filter)==__builtin_offsetof(struct du_ui,paint_hold)+sizeof(uint64_t) &&
               __builtin_offsetof(struct du_ui,key_filter_ctx)==__builtin_offsetof(struct du_ui,key_filter)+sizeof(void *) &&
               __builtin_offsetof(struct du_ui,dialog_only)==__builtin_offsetof(struct du_ui,key_filter_ctx)+sizeof(void *),"fx-explorerkeys key filter precedes fx-u13deskprops dialog-only flag");
_Static_assert(__builtin_types_compatible_p(__typeof__(((struct du_ui *)0)->key_filter),int (*)(struct du_ui *,unsigned,void *)),"fx-explorerkeys key filter signature");
_Static_assert(sizeof(((struct du_ui *)0)->key_filter_ctx)==sizeof(void *),"fx-explorerkeys key filter context width");
_Static_assert(__builtin_types_compatible_p(__typeof__(&du_key_replay),void (*)(struct du_ui *,unsigned,unsigned,int,const unsigned *,unsigned)),"fx-explorerkeys du_key_replay signature");
_Static_assert(DU_DIALOG_REFUSED==-16 && DU_DIALOG_REFUSED==-EBUSY,"fx-nestdlg round 2 refused dialog result (-EBUSY)");
_Static_assert(DU_DIALOG_DEPTH==4,"fx-owned-dialogs-2 dialog stack depth (owners below the current dialog)");
_Static_assert(__builtin_types_compatible_p(__typeof__(&du_message),int (*)(struct du_ui *,int,const char *,const char *,int,const char *const *,unsigned,int,int)),"fx-nestdlg round 2 du_message returns its result");
_Static_assert(__builtin_types_compatible_p(__typeof__(&du_progress),int (*)(struct du_ui *,int,const char *,const char *,unsigned,unsigned)),"fx-nestdlg round 2 du_progress returns its result");
_Static_assert(DU_SCROLLS==4,"fx-deskaccel round 3 scroll notes per present");
_Static_assert(sizeof(struct du_scroll_note)==24 && __builtin_offsetof(struct du_scroll_note,dest)==0 &&
               __builtin_offsetof(struct du_scroll_note,dx)==16 && __builtin_offsetof(struct du_scroll_note,dy)==20,"fx-deskaccel du_scroll_note layout");
_Static_assert(sizeof(((struct du_ui *)0)->scroll_notes)==DU_SCROLLS*sizeof(struct du_scroll_note),"fx-deskaccel scroll note array extent");
_Static_assert(DU_ITEM_SUBMENU==32u && !(DU_ITEM_SUBMENU&(DU_ITEM_DISABLED|DU_ITEM_CHECKED|DU_ITEM_RADIO|DU_ITEM_SEPARATOR|DU_ITEM_DEFAULT)),"fx-bc-fm1 cascade flag distinct");
_Static_assert(DU_SUBMENU_DEPTH==16 && DU_SUBMENU_PROBE==~0u,"fx-bc-fm1 round 2 cascade depth and probe level");
#include "../../apps/libdeskui/textarea.h"
/* fx-os-textaccess: exported caret transport and text-font adapter. */
_Static_assert(DESK_TEXT_CARET==103u,"text caret wire opcode");
_Static_assert(sizeof(((struct du_textarea *)0)->font)==sizeof(struct du_ta_font),"textarea font adapter extent");
_Static_assert(__builtin_offsetof(struct du_textarea,font)==__builtin_offsetof(struct du_textarea,colour_ctx)+sizeof(void *),"textarea font adapter offset");
_Static_assert(sizeof(((struct du_window *)0)->sent_text_caret)==16,"window caret rectangle extent");
_Static_assert(__builtin_types_compatible_p(__typeof__(&du_active_text_caret),struct du_rect (*)(struct du_ui *)),"active text caret signature");
/* fx-os-textaccess review: appended canvas producer preserves the toolkit prefix. */
_Static_assert(__builtin_types_compatible_p(__typeof__(((struct du_ui *)0)->text_caret),struct du_rect (*)(struct du_ui *,const struct du_widget *,void *)),"canvas caret callback signature");
_Static_assert(__builtin_offsetof(struct du_ui,text_caret)==__builtin_offsetof(struct du_ui,undo)+sizeof(((struct du_ui *)0)->undo),"canvas caret callback appended offset");
_Static_assert(sizeof(((struct du_ui *)0)->text_caret)==sizeof(void *),"canvas caret callback extent");
#if defined(__i386__)
_Static_assert(sizeof(struct du_ui)==274268,"UI with canvas caret callback size (fx-resize: du_widget.span_set/span and the du_ui design size and sizable/zoomed state; filesperf3 du_widget growth; fx-bc-fm1 cascade stack appended after key_wait; fx-owned-dialogs owned dialog state; fx-aboutui; fx-deskaccel scroll notes; fx-nestdlg caption flash and parked dialog; fx-ntfswrite round 4 du_widget.tints; fx-explorerperf round 4 paint_hold; fx-explorerkeys key filter)");
_Static_assert(_Alignof(struct du_ui)==4,"UI with canvas caret callback alignment");
_Static_assert(__builtin_offsetof(struct du_ui,text_caret)==273512,"canvas caret callback target offset");
_Static_assert(sizeof(struct du_ta_font)==24,"text font adapter size");
_Static_assert(_Alignof(struct du_ta_font)==4,"text font adapter alignment");
_Static_assert(__builtin_offsetof(struct du_ta_font,ctx)==0,"text font ctx");
_Static_assert(__builtin_offsetof(struct du_ta_font,line_height)==4,"text font line height");
_Static_assert(__builtin_offsetof(struct du_ta_font,ascent)==8,"text font ascent");
_Static_assert(__builtin_offsetof(struct du_ta_font,space)==12,"text font space");
_Static_assert(__builtin_offsetof(struct du_ta_font,width)==16,"text font width callback");
_Static_assert(__builtin_offsetof(struct du_ta_font,draw)==20,"text font draw callback");
_Static_assert(sizeof(struct du_textarea)==208,"textarea with scalable font size");
_Static_assert(__builtin_offsetof(struct du_textarea,caret_hidden)==0,"textarea existing caret offset preserved");
_Static_assert(sizeof(struct du_window)==10120,"native window with caret size (fx-resize: request_zoomed and old_zoomed appended; fx-notify: notify_event and notify_serial appended; fx-owned-dialogs: owned dialog windows; round 2: dialog stack and pop-up windows; fx-bc-ax8 round 3: four tool windows appended; fx-filesresident: process_next appended)");
_Static_assert(__builtin_offsetof(struct du_window,sent_text_caret)==5372,"native window caret offset");
_Static_assert(__builtin_offsetof(struct du_window,notify_event)==5388,"fx-notify du_window.notify_event");
_Static_assert(__builtin_offsetof(struct du_window,notify_serial)==5392,"fx-notify du_window.notify_serial");
/* fx-notify: the SDK notification records (libdeskui deskui.h, ciuki/desktop.h). */
_Static_assert(sizeof(struct ciuki_notification)==56,"fx-notify ciuki_notification size");
_Static_assert(__builtin_offsetof(struct ciuki_notification,app_name)==0,"fx-notify ciuki_notification.app_name");
_Static_assert(__builtin_offsetof(struct ciuki_notification,icon)==4,"fx-notify ciuki_notification.icon");
_Static_assert(__builtin_offsetof(struct ciuki_notification,summary)==8,"fx-notify ciuki_notification.summary");
_Static_assert(__builtin_offsetof(struct ciuki_notification,body)==12,"fx-notify ciuki_notification.body");
_Static_assert(__builtin_offsetof(struct ciuki_notification,category)==16,"fx-notify ciuki_notification.category");
_Static_assert(__builtin_offsetof(struct ciuki_notification,replaces_id)==20,"fx-notify ciuki_notification.replaces_id");
_Static_assert(__builtin_offsetof(struct ciuki_notification,urgency)==24,"fx-notify ciuki_notification.urgency");
_Static_assert(__builtin_offsetof(struct ciuki_notification,timeout_ms)==28,"fx-notify ciuki_notification.timeout_ms");
_Static_assert(__builtin_offsetof(struct ciuki_notification,flags)==32,"fx-notify ciuki_notification.flags");
_Static_assert(__builtin_offsetof(struct ciuki_notification,action_count)==36,"fx-notify ciuki_notification.action_count");
_Static_assert(__builtin_offsetof(struct ciuki_notification,action_key)==40,"fx-notify ciuki_notification.action_key");
_Static_assert(__builtin_offsetof(struct ciuki_notification,action_label)==48,"fx-notify ciuki_notification.action_label");
_Static_assert(sizeof(struct ciuki_notify_event)==40,"fx-notify ciuki_notify_event size");
_Static_assert(__builtin_offsetof(struct ciuki_notify_event,id)==0,"fx-notify ciuki_notify_event.id");
_Static_assert(__builtin_offsetof(struct ciuki_notify_event,kind)==4,"fx-notify ciuki_notify_event.kind");
_Static_assert(__builtin_offsetof(struct ciuki_notify_event,reason)==8,"fx-notify ciuki_notify_event.reason");
_Static_assert(__builtin_offsetof(struct ciuki_notify_event,action)==12,"fx-notify ciuki_notify_event.action");
_Static_assert(__builtin_offsetof(struct ciuki_notify_event,key)==16,"fx-notify ciuki_notify_event.key");
_Static_assert(sizeof(struct desk_notify_request)==60,"fx-notify desk_notify_request size");
_Static_assert(__builtin_offsetof(struct desk_notify_request,serial)==0,"fx-notify desk_notify_request.serial");
_Static_assert(__builtin_offsetof(struct desk_notify_request,replaces)==4,"fx-notify desk_notify_request.replaces");
_Static_assert(__builtin_offsetof(struct desk_notify_request,urgency)==8,"fx-notify desk_notify_request.urgency");
_Static_assert(__builtin_offsetof(struct desk_notify_request,flags)==12,"fx-notify desk_notify_request.flags");
_Static_assert(__builtin_offsetof(struct desk_notify_request,timeout_ms)==16,"fx-notify desk_notify_request.timeout_ms");
_Static_assert(__builtin_offsetof(struct desk_notify_request,app)==20,"fx-notify desk_notify_request.app");
_Static_assert(__builtin_offsetof(struct desk_notify_request,icon)==24,"fx-notify desk_notify_request.icon");
_Static_assert(__builtin_offsetof(struct desk_notify_request,category)==28,"fx-notify desk_notify_request.category");
_Static_assert(__builtin_offsetof(struct desk_notify_request,summary)==32,"fx-notify desk_notify_request.summary");
_Static_assert(__builtin_offsetof(struct desk_notify_request,body)==36,"fx-notify desk_notify_request.body");
_Static_assert(__builtin_offsetof(struct desk_notify_request,action_count)==40,"fx-notify desk_notify_request.action_count");
_Static_assert(__builtin_offsetof(struct desk_notify_request,action_key)==44,"fx-notify desk_notify_request.action_key");
_Static_assert(__builtin_offsetof(struct desk_notify_request,action_label)==52,"fx-notify desk_notify_request.action_label");
_Static_assert(DESK_NOTIFY==106u && DESK_NOTIFY_EVENT==107u,"fx-notify wire opcodes");
_Static_assert(__builtin_offsetof(struct du_window,present_rendered)==40,"native window existing presenter offset preserved");
#else
_Static_assert(__builtin_offsetof(struct du_ta_font,ctx)==0,"native text font ctx");
_Static_assert(__builtin_offsetof(struct du_ta_font,line_height)==sizeof(void *),"native text font line height");
_Static_assert(__builtin_offsetof(struct du_ta_font,ascent)==sizeof(void *)+4,"native text font ascent");
_Static_assert(__builtin_offsetof(struct du_ta_font,space)==sizeof(void *)+8,"native text font space");
_Static_assert(__builtin_offsetof(struct du_ta_font,width)==24,"native text font width callback");
_Static_assert(__builtin_offsetof(struct du_ta_font,draw)==32,"native text font draw callback");
_Static_assert(sizeof(struct du_ta_font)==40,"native text font adapter size");
_Static_assert(__builtin_offsetof(struct du_window,sent_text_caret)==__builtin_offsetof(struct du_window,power_reply_pending)+4,"native window caret offset");
_Static_assert(__builtin_offsetof(struct du_window,notify_event)==__builtin_offsetof(struct du_window,sent_text_caret)+16,"fx-notify native du_window.notify_event");
_Static_assert(__builtin_offsetof(struct du_window,notify_serial)==__builtin_offsetof(struct du_window,notify_event)+sizeof(void *),"fx-notify native du_window.notify_serial");
#endif

/* fx-u13deskprops: additive SDK state, preserving every existing field offset. */
_Static_assert(DESK_FOLDER_SELECT==141u,"Find Target chunked selection opcode");
_Static_assert(sizeof(((struct du_ui *)0)->dialog_only)==4,"standalone sheet flag width");
_Static_assert(__builtin_offsetof(struct du_ui,dialog_only)==__builtin_offsetof(struct du_ui,key_filter_ctx)+sizeof(void *),"standalone sheet flag follows the existing UI prefix");
/* fx-resize: the design size and the sizable/zoomed state follow dialog_only, the last field before them. */
_Static_assert(__builtin_offsetof(struct du_ui,design_width)==__builtin_offsetof(struct du_ui,dialog_only)+4,"fx-resize du_ui state follows dialog_only");
_Static_assert(sizeof(struct du_ui)==((__builtin_offsetof(struct du_ui,zoomed)+4+_Alignof(struct du_ui)-1)/_Alignof(struct du_ui))*_Alignof(struct du_ui),"standalone sheet UI extent (fx-resize: zoomed last)");
_Static_assert(sizeof(((struct du_window *)0)->dialog_fallback_pending)==4,"fallback visibility retry width");
_Static_assert(__builtin_offsetof(struct du_window,dialog_fallback_pending)==__builtin_offsetof(struct du_window,process_next)+sizeof(void *),"fallback visibility retry follows the existing window prefix");
/* fx-resize: the pending maximised state follows dialog_fallback_pending. */
_Static_assert(__builtin_offsetof(struct du_window,request_zoomed)==__builtin_offsetof(struct du_window,dialog_fallback_pending)+4,"fx-resize du_window state follows dialog_fallback_pending");
_Static_assert(sizeof(struct du_window)==((__builtin_offsetof(struct du_window,first_paint_safe)+4+_Alignof(struct du_window)-1)/_Alignof(struct du_window))*_Alignof(struct du_window),"fallback window extent (fx-uiperf: first_paint_safe last)");
#if defined(__i386__)
_Static_assert(__builtin_offsetof(struct du_ui,dialog_only)==274248,"i686 standalone sheet flag offset");
_Static_assert(__builtin_offsetof(struct du_window,dialog_fallback_pending)==10104,"i686 fallback visibility retry offset");
#endif

/* fx-topmost: additive native window request and toolkit flags. */
_Static_assert(DESK_SET_WINDOW_FLAGS==101u,"fx-topmost wire opcode");
_Static_assert(DESK_NATIVE_TOPMOST==1u,"fx-topmost band flag");
_Static_assert(DESK_NATIVE_TOPMOST_MENU==2u,"fx-topmost menu flag");
_Static_assert(DESK_NATIVE_FLAGS==3u,"fx-topmost valid flags");
_Static_assert(DU_WINDOW_TOPMOST==1u,"fx-topmost toolkit band flag");
_Static_assert(DU_WINDOW_TOPMOST_MENU==2u,"fx-topmost toolkit menu flag");
_Static_assert(DESK_NATIVE_DETACHED==8u,"fx-extractprogress detached window flag");
_Static_assert(DESK_NATIVE_VALID==(DESK_NATIVE_FLAGS|DESK_NATIVE_DETACHED),"fx-extractprogress valid native flags");
_Static_assert(DU_WINDOW_DETACHED==DESK_NATIVE_DETACHED,"fx-extractprogress toolkit detached flag");
_Static_assert(DU_THUMBS == 4,"fx-thumbnails appended view value");
/* fx-files-nav: additive native toolkit layout, no kernel/wire record changes. */
_Static_assert(sizeof(((struct du_widget *)0)->no_tabstop)==1,"fx-tabnav no_tabstop width");
_Static_assert(__builtin_offsetof(struct du_widget,no_tabstop)==__builtin_offsetof(struct du_widget,tip)+96,"fx-tabnav no_tabstop offset (existing padding before help)");
_Static_assert(sizeof(struct du_icon_position)==8,"fx-files-nav du_icon_position size");
_Static_assert(_Alignof(struct du_icon_position)==4,"fx-files-nav du_icon_position alignment");
_Static_assert(__builtin_offsetof(struct du_icon_position,x)==0,"fx-files-nav du_icon_position.x");
_Static_assert(__builtin_offsetof(struct du_icon_position,y)==4,"fx-files-nav du_icon_position.y");
#if defined(__i386__)
_Static_assert(sizeof(struct du_widget)==2668,"fx-files-nav du_widget size (fx-resize: span_set, span[4] appended; fx-browser2-ui: closable_tab_width appended; filesperf3: item_shown, item_ctx; fx-ntfswrite round 4: tints)");
/* fx-ntfswrite round 4: the row-aligned list tints appended after item_ctx. */
_Static_assert(__builtin_offsetof(struct du_widget,tints)==__builtin_offsetof(struct du_widget,item_ctx)+sizeof(void *),"du_widget.tints appended");
/* fx-browser2-ui: dedicated closable browser tab strip field, appended after hotkey_capture. */
_Static_assert(sizeof(((struct du_widget *)0)->closable_tab_width)==4,"closable tab width field width");
_Static_assert(__builtin_offsetof(struct du_widget,closable_tab_width)==__builtin_offsetof(struct du_widget,hotkey_capture)+4,"closable tab width follows hotkey_capture");
#if defined(__i386__)
_Static_assert(__builtin_offsetof(struct du_widget,closable_tab_width)==2640,"closable tab width i686 offset");
_Static_assert(__builtin_offsetof(struct du_widget,item_shown)==2644,"filesperf3 virtual list callback i686 offset");
_Static_assert(__builtin_offsetof(struct du_widget,item_ctx)==2648,"filesperf3 virtual list context i686 offset");
#endif
/* fx-area-shell filesperf3: the virtual list view callback (LVN_GETDISPINFO), appended after closable_tab_width. */
_Static_assert(__builtin_types_compatible_p(__typeof__(((struct du_widget *)0)->item_shown),void (*)(struct du_widget *,unsigned,void *)),"virtual list callback signature");
_Static_assert(__builtin_offsetof(struct du_widget,item_shown)>=__builtin_offsetof(struct du_widget,closable_tab_width)+4,"virtual list callback follows closable_tab_width");
_Static_assert(__builtin_offsetof(struct du_widget,item_ctx)==__builtin_offsetof(struct du_widget,item_shown)+sizeof(void *),"virtual list context follows its callback");
/* fx-browser2-ui round 3: internal drag of rows (list.c): the mode value of du_widget.file_drag and the DU_EV_DRAG key of the drop. */
_Static_assert(DU_FILE_DRAG_INTERNAL==2,"internal list drag mode value");
_Static_assert(DU_DRAG_DROP==0x100u,"internal list drag drop key value");
_Static_assert(!(DU_DRAG_DROP&(DU_SELECT_PENDING|DU_SELECT_RELEASE)) && DU_DRAG_DROP>2,"drop key distinct from buttons and select flags");
_Static_assert(__builtin_offsetof(struct du_widget,no_tabstop)==1530,"fx-tabnav i686 no_tabstop offset");
_Static_assert(__builtin_offsetof(struct du_widget,help)==1532,"fx-tabnav existing help offset preserved");
_Static_assert(__builtin_offsetof(struct du_widget,secret)==1176,"fx-bc nw1 password mask offset");
_Static_assert(sizeof(((struct du_widget *)0)->secret)==4,"fx-bc nw1 password mask width");
_Static_assert(__builtin_offsetof(struct du_widget,icon_positions)==1536,"fx-files-nav du_widget.icon_positions");
_Static_assert(__builtin_offsetof(struct du_widget,suggestions)==1540,"fx-files-nav du_widget.suggestions");
_Static_assert(__builtin_offsetof(struct du_widget,previews)==1544,"fx-thumbnails du_widget.previews");
_Static_assert(__builtin_offsetof(struct du_widget,own_find)==1548,"fx-shotfix1 du_widget.own_find");
_Static_assert(__builtin_offsetof(struct du_widget,find)==1552,"fx-shotfix1 du_widget.find");
_Static_assert(sizeof(((struct du_widget *)0)->find)==16,"fx-shotfix1 du_widget.find extent");
_Static_assert(__builtin_offsetof(struct du_widget,find_len)==1568,"fx-shotfix1 du_widget.find_len");
_Static_assert(__builtin_offsetof(struct du_widget,find_ns)==1572,"fx-shotfix1 du_widget.find_ns");
#endif
_Static_assert(sizeof(struct du_font_choice)==88,"fx-gaps-b font choice size");
_Static_assert(_Alignof(struct du_font_choice)==4,"fx-gaps-b font choice alignment");
_Static_assert(__builtin_offsetof(struct du_font_choice,family)==0,"font choice family");
_Static_assert(__builtin_offsetof(struct du_font_choice,style)==64,"font choice style");
_Static_assert(__builtin_offsetof(struct du_font_choice,points)==68,"font choice points");
_Static_assert(__builtin_offsetof(struct du_font_choice,underline)==72,"font choice underline");
_Static_assert(__builtin_offsetof(struct du_font_choice,strikeout)==76,"font choice strikeout");
_Static_assert(__builtin_offsetof(struct du_font_choice,color)==80,"font choice color");
_Static_assert(__builtin_offsetof(struct du_font_choice,charset)==84,"font choice charset");
_Static_assert(DU_FILE_NAME==766u,"native maximum UTF-8 component");
_Static_assert(DU_FONT_SCREEN==1u,"native screen font source");
_Static_assert(DU_FONT_PRINTER==2u,"native printer font source");
#if defined(__i386__)
_Static_assert(sizeof(struct du_font_face)==12,"native font catalog face");
_Static_assert(_Alignof(struct du_font_face)==4,"native font catalog alignment");
_Static_assert(__builtin_offsetof(struct du_font_face,family)==0,"font catalog family");
_Static_assert(__builtin_offsetof(struct du_font_face,scripts)==4,"font catalog scripts");
_Static_assert(__builtin_offsetof(struct du_font_face,sources)==8,"font catalog sources");
#endif
/* G16B native common-dialog contracts; no kernel or wire IDs added. */
_Static_assert(DU_FILE_ALLOW_MULTIPLE==32u,"G16B DU_FILE_ALLOW_MULTIPLE");
_Static_assert(DU_FILE_READONLY_BOX==64u,"G16B DU_FILE_READONLY_BOX");
_Static_assert(DU_FILE_READONLY==128u,"G16B DU_FILE_READONLY");
_Static_assert(DU_FILE_CREATE_PROMPT==256u,"fx-cd2 DU_FILE_CREATE_PROMPT");
_Static_assert(DU_FILE_FORCE_SHOW_HIDDEN==512u,"fx-sshchk round 4 DU_FILE_FORCE_SHOW_HIDDEN (OFN_FORCESHOWHIDDEN)");
_Static_assert(DU_FILE_ATTR_READONLY==0x01u,"fx-sshchk round 4 DU_FILE_ATTR_READONLY");
_Static_assert(DU_FILE_ATTR_HIDDEN==0x02u,"fx-sshchk round 4 DU_FILE_ATTR_HIDDEN");
_Static_assert(DU_FILE_ATTR_SYSTEM==0x04u,"fx-sshchk round 4 DU_FILE_ATTR_SYSTEM");
_Static_assert(DU_FILE_ATTR_KNOWN==0x80000000u,"fx-sshchk round 4 DU_FILE_ATTR_KNOWN");
_Static_assert(sizeof(struct du_folder_view)==8,"fx-sshchk round 4 du_folder_view size");
_Static_assert(__builtin_offsetof(struct du_folder_view,show_hidden)==0,"fx-sshchk round 4 du_folder_view.show_hidden");
_Static_assert(__builtin_offsetof(struct du_folder_view,hide_system)==4,"fx-sshchk round 4 du_folder_view.hide_system");
/* fx-sshchk round 5: WM_SETTINGCHANGE "ShellState" (desktop opcode 128, after 127 GPU_WINDOW_EVENT). */
_Static_assert(DU_SETTING_SHELLSTATE==1u,"fx-sshchk round 5 DU_SETTING_SHELLSTATE");
_Static_assert(DU_SETTING_INTL==2u,"fx-sshchk round 7 DU_SETTING_INTL");
_Static_assert(DU_SETTING_ENVIRONMENT==3u,"fx-sshchk round 7 DU_SETTING_ENVIRONMENT");
_Static_assert(DU_SETTING_POLICY==4u,"fx-sshchk round 7 DU_SETTING_POLICY");
_Static_assert(DU_SETTING_METRICS==5u,"fx-sshchk round 7 DU_SETTING_METRICS");
_Static_assert(DU_SETTING_COLORS==6u,"fx-sshchk round 7 DU_SETTING_COLORS");
_Static_assert(DU_SETTING_SPI==7u,"fx-sshchk round 7 DU_SETTING_SPI");
_Static_assert(DESK_SETTING_CHANGED==128,"fx-sshchk round 5 DESK_SETTING_CHANGED");
_Static_assert(DESK_SETTING_SHELLSTATE==1u,"fx-sshchk round 5 DESK_SETTING_SHELLSTATE");
_Static_assert(DESK_SETTING_LAST==7u,"fx-sshchk round 7 DESK_SETTING_LAST");
_Static_assert(DESK_SETTING_INTL==2u,"fx-sshchk round 7 DESK_SETTING_INTL");
_Static_assert(DESK_SETTING_ENVIRONMENT==3u,"fx-sshchk round 7 DESK_SETTING_ENVIRONMENT");
_Static_assert(DESK_SETTING_POLICY==4u,"fx-sshchk round 7 DESK_SETTING_POLICY");
_Static_assert(DESK_SETTING_METRICS==5u,"fx-sshchk round 7 DESK_SETTING_METRICS");
_Static_assert(DESK_SETTING_COLORS==6u,"fx-sshchk round 7 DESK_SETTING_COLORS");
_Static_assert(DESK_SETTING_SPI==7u,"fx-sshchk round 7 DESK_SETTING_SPI");
_Static_assert(DESK_SPI_SETDESKWALLPAPER==20u,"fx-sshchk round 7 DESK_SPI_SETDESKWALLPAPER");
_Static_assert(DESK_SPI_SETDESKPATTERN==21u,"fx-sshchk round 7 DESK_SPI_SETDESKPATTERN");
_Static_assert(DESK_SETTING_NOTIFY==1u,"fx-sshchk round 5 DESK_SETTING_NOTIFY");
/* fx-sshchk round 8: SetSysColors for the session (desktop opcode 129, after 128 SETTING_CHANGED). */
_Static_assert(DESK_SYSCOLORS==129,"fx-sshchk round 8 DESK_SYSCOLORS");
_Static_assert(DESK_SYSCOLORS_COUNT==29u,"fx-sshchk round 8 DESK_SYSCOLORS_COUNT");
_Static_assert(DESK_SYSCOLORS_MASK==0x1fffffffu,"fx-sshchk round 8 DESK_SYSCOLORS_MASK");
_Static_assert(DESK_SYSCOLORS_BYTES==124u,"fx-sshchk round 8 DESK_SYSCOLORS_BYTES");
_Static_assert(DESK_SYSCOLORS_BYTES==8u+4u*DESK_SYSCOLORS_COUNT,"fx-sshchk round 8 DESK_SYSCOLORS payload");
_Static_assert(16u+DESK_SYSCOLORS_BYTES<=256u,"fx-sshchk round 8 DESK_SYSCOLORS fits one channel message");
_Static_assert(DESK_SHELLSTATE_SHOW_HIDDEN==0x01u,"fx-sshchk round 5 DESK_SHELLSTATE_SHOW_HIDDEN");
_Static_assert(DESK_SHELLSTATE_HIDE_SYSTEM==0x02u,"fx-sshchk round 5 DESK_SHELLSTATE_HIDE_SYSTEM");
_Static_assert(DESK_SHELLSTATE_HIDE_EXTENSIONS==0x04u,"fx-sshchk round 5 DESK_SHELLSTATE_HIDE_EXTENSIONS");
_Static_assert(DESK_SHELLSTATE_ATTRIBUTES==0x08u,"fx-sshchk round 5 DESK_SHELLSTATE_ATTRIBUTES");
_Static_assert(DESK_SHELLSTATE_SINGLE_CLICK==0x10u,"fx-sshchk round 5 DESK_SHELLSTATE_SINGLE_CLICK");
_Static_assert(DESK_SHELLSTATE_SEPARATE_WINDOWS==0x20u,"fx-sshchk round 5 DESK_SHELLSTATE_SEPARATE_WINDOWS");
_Static_assert(DESK_SHELLSTATE_PLAIN_NTFS==0x40u,"fx-uismall plain NTFS colour transport");
_Static_assert(DESK_SHELLSTATE_KNOWN==0x80000000u,"fx-sshchk round 5 DESK_SHELLSTATE_KNOWN");
_Static_assert(DESK_SHELLSTATE_VALUES==0x8000007fu,"fx-sshchk round 5 DESK_SHELLSTATE_VALUES");
_Static_assert(DESK_SETTINGS_SHELLSTATE==13u,"fx-sshchk round 5 DESK_SETTINGS_SHELLSTATE (after 12 FOLDER_CLICK)");
_Static_assert(DESK_SETTINGS_RESTART==14u,"fx-ndis round 33 DESK_SETTINGS_RESTART (after 13 SHELLSTATE)");
#include "../../apps/desktop/explorer_settings.h"
/* fx-sshchk round 5: the Windows registry values of Folder Options (apps/desktop/explorer_settings.h):
 * SHELLSTATE flag bits (Wine/Windows shlobj.h bit order), the REGSHELLSTATE and CABINETSTATE sizes. */
_Static_assert(DESK_EXPLORER_SHELLSTATE_BYTES==36u,"fx-sshchk round 5 REGSHELLSTATE bytes");
_Static_assert(DESK_EXPLORER_CABINET_BYTES==12u,"fx-sshchk round 5 CABINETSTATE bytes");
_Static_assert(DESK_SS_SHOWALLOBJECTS==0x0001u,"fx-sshchk round 5 fShowAllObjects");
_Static_assert(DESK_SS_SHOWEXTENSIONS==0x0002u,"fx-sshchk round 5 fShowExtensions");
_Static_assert(DESK_SS_SHOWSYSFILES==0x0008u,"fx-sshchk round 5 fShowSysFiles");
_Static_assert(DESK_SS_SHOWCOMPCOLOR==0x0010u,"fx-uismall fShowCompColor");
_Static_assert(DESK_SS_DOUBLECLICKINWEBVIEW==0x0020u,"fx-sshchk round 5 fDoubleClickInWebView");
_Static_assert(DESK_SS_SHOWATTRIBCOL==0x0200u,"fx-sshchk round 5 fShowAttribCol");
_Static_assert(DESK_SS_SHOWSUPERHIDDEN==0x8000u,"fx-sshchk round 5 fShowSuperHidden");
_Static_assert(DESK_CS_NEWWINDOWMODE==0x0020u,"fx-sshchk round 5 CABINETSTATE fNewWindowMode");
_Static_assert(sizeof(struct desk_explorer_view)==28,"fx-sshchk round 5 desk_explorer_view size");
_Static_assert(__builtin_offsetof(struct desk_explorer_view,show_hidden)==0,"fx-sshchk round 5 desk_explorer_view.show_hidden");
_Static_assert(__builtin_offsetof(struct desk_explorer_view,hide_system)==4,"fx-sshchk round 5 desk_explorer_view.hide_system");
_Static_assert(__builtin_offsetof(struct desk_explorer_view,hide_extensions)==8,"fx-sshchk round 5 desk_explorer_view.hide_extensions");
_Static_assert(__builtin_offsetof(struct desk_explorer_view,attributes)==12,"fx-sshchk round 5 desk_explorer_view.attributes");
_Static_assert(__builtin_offsetof(struct desk_explorer_view,single_click)==16,"fx-sshchk round 5 desk_explorer_view.single_click");
_Static_assert(__builtin_offsetof(struct desk_explorer_view,separate_windows)==20,"fx-sshchk round 5 desk_explorer_view.separate_windows");
_Static_assert(__builtin_offsetof(struct desk_explorer_view,show_comp_color)==24,"fx-uismall desk_explorer_view.show_comp_color");
#include "../../apps/desktop/foreground_settings.h"
/* fx-xprocwin round 3: HKCU\Control Panel\Desktop ForegroundLockTimeout/ForegroundFlashCount (foreground_settings.h). */
_Static_assert(DESK_FG_REGISTRY_HAS_TIMEOUT==1u && DESK_FG_REGISTRY_HAS_FLASH==2u,"fx-xprocwin round 3 foreground registry value bits");
_Static_assert(DESK_FG_REGISTRY_TIMEOUT_MAX==0x7fffffffu && DESK_FG_REGISTRY_FLASH_MAX==1000u,"fx-xprocwin round 3 foreground registry clamps");
_Static_assert(sizeof(struct desk_fg_registry)==12,"fx-xprocwin round 3 desk_fg_registry size");
_Static_assert(__builtin_offsetof(struct desk_fg_registry,timeout_ms)==0,"fx-xprocwin round 3 desk_fg_registry.timeout_ms");
_Static_assert(__builtin_offsetof(struct desk_fg_registry,flash_count)==4,"fx-xprocwin round 3 desk_fg_registry.flash_count");
_Static_assert(__builtin_offsetof(struct desk_fg_registry,present)==8,"fx-xprocwin round 3 desk_fg_registry.present");
_Static_assert(DU_FONT_FIXED_CELL==2u,"G16B DU_FONT_FIXED_CELL");
#if defined(__i386__)
_Static_assert(sizeof(struct du_file_result)==20,"G16B du_file_result size");
_Static_assert(__builtin_offsetof(struct du_file_result,files)==0,"G16B du_file_result.files");
_Static_assert(__builtin_offsetof(struct du_file_result,capacity)==4,"G16B du_file_result.capacity");
_Static_assert(__builtin_offsetof(struct du_file_result,required)==8,"G16B du_file_result.required");
_Static_assert(__builtin_offsetof(struct du_file_result,count)==12,"G16B du_file_result.count");
_Static_assert(__builtin_offsetof(struct du_file_result,read_only)==16,"G16B du_file_result.read_only");
_Static_assert(sizeof(struct du_file_entry)==784,"native UTF-8 file entry size");
_Static_assert(__builtin_offsetof(struct du_file_entry,name)==0,"native file entry name");
_Static_assert(__builtin_offsetof(struct du_file_entry,directory)==768,"native file entry kind");
_Static_assert(__builtin_offsetof(struct du_file_entry,size)==772,"native file entry size field");
_Static_assert(__builtin_offsetof(struct du_file_entry,attributes)==780,"fx-sshchk round 4 native file entry attributes");
_Static_assert(sizeof(struct du_file_options)==68,"G16B du_file_options size (fx-bigfolders: list_each appended)");
_Static_assert(__builtin_offsetof(struct du_file_options,flags)==0,"G16B du_file_options.flags");
_Static_assert(__builtin_offsetof(struct du_file_options,title)==4,"G16B du_file_options.title");
_Static_assert(__builtin_offsetof(struct du_file_options,folder)==8,"G16B du_file_options.folder");
_Static_assert(__builtin_offsetof(struct du_file_options,name)==12,"G16B du_file_options.name");
_Static_assert(__builtin_offsetof(struct du_file_options,filters)==16,"G16B du_file_options.filters");
_Static_assert(__builtin_offsetof(struct du_file_options,filter_count)==20,"G16B du_file_options.filter_count");
_Static_assert(__builtin_offsetof(struct du_file_options,filter_index)==24,"G16B du_file_options.filter_index");
_Static_assert(__builtin_offsetof(struct du_file_options,default_ext)==28,"G16B du_file_options.default_ext");
_Static_assert(__builtin_offsetof(struct du_file_options,lister)==32,"G16B du_file_options.lister");
_Static_assert(__builtin_offsetof(struct du_file_options,lister_ctx)==36,"G16B du_file_options.lister_ctx");
_Static_assert(__builtin_offsetof(struct du_file_options,make_dir)==40,"G16B du_file_options.make_dir");
_Static_assert(__builtin_offsetof(struct du_file_options,make_dir_ctx)==44,"G16B du_file_options.make_dir_ctx");
_Static_assert(__builtin_offsetof(struct du_file_options,result)==48,"G16B du_file_options.result");
_Static_assert(__builtin_offsetof(struct du_file_options,rename_item)==52,"fx-gaps-b D05/fx-rfix-gaps M02 du_file_options.rename_item");
_Static_assert(__builtin_offsetof(struct du_file_options,remove_item)==56,"fx-gaps-b D05/fx-rfix-gaps M02 du_file_options.remove_item");
_Static_assert(__builtin_offsetof(struct du_file_options,operation_ctx)==60,"fx-gaps-b D05/fx-rfix-gaps M02 du_file_options.operation_ctx");
_Static_assert(__builtin_offsetof(struct du_file_options,list_each)==64,"fx-bigfolders du_file_options.list_each");
/* fx-gaps-b single-click activation is fx-explorer's DU_LIST_SINGLE_CLICK bit of the one padding byte. */
_Static_assert(__builtin_offsetof(struct du_widget,list_options)==1531,"fx-gaps-b/fx-explorer du_widget list options padding");
_Static_assert(DU_FOLDER_EDITBOX==4096u,"fx-gaps-b DU_FOLDER_EDITBOX");
_Static_assert(sizeof(struct du_folder_options)==48,"G16B du_folder_options size (fx-bigfolders: list_each appended)");
_Static_assert(__builtin_offsetof(struct du_folder_options,title)==0,"G16B du_folder_options.title");
_Static_assert(__builtin_offsetof(struct du_folder_options,prompt)==4,"G16B du_folder_options.prompt");
_Static_assert(__builtin_offsetof(struct du_folder_options,root)==8,"G16B du_folder_options.root");
_Static_assert(__builtin_offsetof(struct du_folder_options,initial)==12,"G16B du_folder_options.initial");
_Static_assert(__builtin_offsetof(struct du_folder_options,flags)==16,"G16B du_folder_options.flags");
_Static_assert(__builtin_offsetof(struct du_folder_options,lister)==20,"G16B du_folder_options.lister");
_Static_assert(__builtin_offsetof(struct du_folder_options,lister_ctx)==24,"G16B du_folder_options.lister_ctx");
_Static_assert(__builtin_offsetof(struct du_folder_options,list_each)==44,"fx-bigfolders du_folder_options.list_each");
_Static_assert(__builtin_offsetof(struct du_folder_options,make_dir)==28,"G16B du_folder_options.make_dir");
_Static_assert(__builtin_offsetof(struct du_folder_options,make_dir_ctx)==32,"G16B du_folder_options.make_dir_ctx");
_Static_assert(__builtin_offsetof(struct du_folder_options,rename_dir)==36,"G16B du_folder_options.rename_dir");
_Static_assert(__builtin_offsetof(struct du_folder_options,rename_dir_ctx)==40,"G16B du_folder_options.rename_dir_ctx");
_Static_assert(sizeof(du_rename_fn)==4,"G16B folder rename callback");
_Static_assert(sizeof(du_remove_fn)==4,"picker remove callback");
#endif
#if defined(__i386__)
/* Extent/offsets of the integrated toolkit; the older oracle was stale. */
_Static_assert(sizeof(struct du_window)==10120,"G11B toolkit window extent (fx-resize: 8 bytes appended; fx-notify: 8 bytes appended; fx-owned-dialogs: owned dialog windows; round 2: dialog stack and pop-up windows; fx-bc-ax8 round 3: four tool windows appended; fx-filesresident: process_next appended)");
_Static_assert(__builtin_offsetof(struct du_window,power_event)==5360,"G11B toolkit power callback");
_Static_assert(__builtin_offsetof(struct du_window,power_serial)==5364,"G11B toolkit power serial");
_Static_assert(__builtin_offsetof(struct du_window,power_reply_pending)==5368,"G11B toolkit power reply");
#endif
/* fx-dosmode-merge: both desktop extensions keep distinct opcodes. */
_Static_assert(DESK_FOLDER_PATH == 97, "fx-shell-gaps1 folder path opcode");
_Static_assert(DESK_FOLDER_OPEN == 98, "fx-shell-gaps1 folder open opcode");
_Static_assert(DESK_URL_OPEN == 133, "fx-mail round 4 Mail link open opcode (130 is DESK_ACCESS_LISTENERS, 131/132 fx-xprocwin)");
_Static_assert(DESK_URL_OPEN_MAX == 2047u, "fx-mail round 3 Mail link length (the hosted view's URL limit less its NUL)");
_Static_assert(16u + DESK_ARG_MAX <= 256u, "fx-mail round 3 DESK_URL_OPEN chunk fits one channel message");
_Static_assert(DESK_DOS_POLICY == 99, "fx-pif policy opcode");
_Static_assert(DESK_DOS_MODE == 100, "fx-dosmode session opcode");
_Static_assert(DESK_DOS_MODE_GUEST == 2u && DESK_DOS_MODE_WARN == 1u, "fx-gap61 DOS_MODE flags");
_Static_assert(DESK_DOS_SAVER == 1u, "fx-pif screen saver flag");
_Static_assert(DESK_DOS_EXCLUSIVE == 2u, "fx-pif mouse exclusive flag");
_Static_assert(DESK_DOS_FLAGS == 3u, "fx-pif policy flags");
_Static_assert(DESK_DOS_MODE_WARN == 1u, "fx-dosmode warning flag");
_Static_assert(DESK_POWER_EVENT == 87, "G11B desktop power event");
_Static_assert(DESK_POWER_REPLY == 88, "G11B desktop power reply");
_Static_assert(DESK_MIXER_SET==22u,"G22B preserves the mixer opcode");
/* Appended after the display-engine pair (DESK_GFX_*_ENGINE 38/39) at staging. */
_Static_assert(DESK_JOYSTICK==40 && DESK_JOYSTICK_RESULT==41,"joystick desktop opcodes");
_Static_assert(__builtin_offsetof(struct desk_packet,joystick)==0 && sizeof(((struct desk_packet *)0)->joystick)==100,"joystick decoded payload");
/* fx-19 shell drag and drop: appended after the joystick pair; cursor IDs appended after help (21). */
_Static_assert(DESK_DRAG_BEGIN==42 && DESK_DRAG_OVER==43 && DESK_DRAG_STATUS==44 && DESK_DRAG_DROP==45 &&
               DESK_DRAG_END==46 && DESK_ACCEPT_FILES==47 && DESK_DROP_FILES==48,"drag-and-drop desktop opcodes");
_Static_assert(DESK_CURSOR_HELP==21 && DESK_CURSOR_DRAG_MOVE==22 && DESK_CURSOR_DRAG_COPY==23 && DESK_CURSOR_DRAG_LINK==24 &&
               DESK_CURSOR_COUNT==25,"drag-and-drop cursor IDs");
_Static_assert(DESK_DRAG_ITEMS==4096u,"drag data object item bound");
_Static_assert(DESK_V3_TRAY_ICON==85 && DESK_V3_TRAY_BALLOON==86 && DESK_V3_TRAY_EVENT==90 && DESK_V3_FLASH==91,"G18 desktop opcodes");
_Static_assert(DESK_FLASH_STOP==0 && DESK_FLASH_CAPTION==1 && DESK_FLASH_TRAY==2 && DESK_FLASH_ALL==3 &&
               DESK_FLASH_TIMER==4 && DESK_FLASH_TIMERNOFG==12 && DESK_FLASH_MASK==15,"fx-fglock FLASHWINFO flags");
_Static_assert(sizeof(((struct desk_packet *)0)->tooltip)==128,"G18 UTF-8 tray tooltip bound");
_Static_assert(__builtin_offsetof(struct ciuki_dosvm_command,launch.reserved[1])==88,"launch joystick device");
_Static_assert(__builtin_offsetof(struct ciuki_dosvm_command,launch.reserved[2])==92,"launch joystick generation");
_Static_assert(__builtin_offsetof(struct ciuki_dosvm_command,launch.reserved[3])==96,"launch second joystick device");
_Static_assert(__builtin_offsetof(struct ciuki_dosvm_command,launch.reserved[4])==100,"launch second joystick generation");
_Static_assert(__builtin_offsetof(struct ciuki_dosvm_command,launch.reserved[5])==104,"launch joystick mode");
_Static_assert(__builtin_offsetof(struct ciuki_dosvm_command,launch.reserved[6])==108,"launch joystick session");
/* G13: a native program fault reuses the 224-byte Win32 fault record (kind 6, appended to w32_report_action). */
#include <ciuki/w32_diagnostics.h>
_Static_assert(W32_REPORT_CRASH==1 && W32_REPORT_REFUSE==2 && W32_REPORT_NEXT==3 && W32_REPORT_CLOSE==4 &&
               W32_REPORT_REASON==5 && W32_REPORT_NATIVE_FAULT==6,"native fault record kind");
_Static_assert(sizeof(struct ciuki_w32_fault)==224,"fault record size");
_Static_assert(__builtin_offsetof(struct ciuki_w32_fault,code)==12 && __builtin_offsetof(struct ciuki_w32_fault,eip)==16 &&
               __builtin_offsetof(struct ciuki_w32_fault,offset)==20 && __builtin_offsetof(struct ciuki_w32_fault,valid)==24 &&
               __builtin_offsetof(struct ciuki_w32_fault,registers)==28 && __builtin_offsetof(struct ciuki_w32_fault,stack)==64 &&
               __builtin_offsetof(struct ciuki_w32_fault,exe)==96 && __builtin_offsetof(struct ciuki_w32_fault,module)==160,"fault record fields");
#include "../../sdk/win32/include/w32/clipboard_formats.h"
_Static_assert(CF_TEXT==1u,"G5 Win32 CF_TEXT");
_Static_assert(CF_BITMAP==2u,"G5 Win32 CF_BITMAP");
_Static_assert(CF_METAFILEPICT==3u,"G5 Win32 CF_METAFILEPICT");
_Static_assert(CF_OEMTEXT==7u,"G5 Win32 CF_OEMTEXT");
_Static_assert(CF_DIB==8u,"G5 Win32 CF_DIB");
_Static_assert(CF_PALETTE==9u,"G5 Win32 CF_PALETTE");
_Static_assert(CF_UNICODETEXT==13u,"G5 Win32 CF_UNICODETEXT");
_Static_assert(CF_ENHMETAFILE==14u,"G5 Win32 CF_ENHMETAFILE");
_Static_assert(CF_HDROP==15u,"G5 Win32 CF_HDROP");
_Static_assert(CF_LOCALE==16u,"G5 Win32 CF_LOCALE");
_Static_assert(CF_DIBV5==17u,"G5 Win32 CF_DIBV5");
_Static_assert(WM_RENDERFORMAT==773u,"G5 Win32 WM_RENDERFORMAT");
_Static_assert(WM_RENDERALLFORMATS==774u,"G5 Win32 WM_RENDERALLFORMATS");
/* G5: append after G3; the byte protocol is independent of pointer width. */
_Static_assert(DESK_CLIPBOARD==92u,"G5 DESK_CLIPBOARD");
_Static_assert(DESK_CLIPBOARD_EVENT==93u,"G5 DESK_CLIPBOARD_EVENT");
_Static_assert(DESK_DOS_CLIPBOARD==94u,"G5 DESK_DOS_CLIPBOARD");
_Static_assert(DESK_V3_CLIPBOARD==80u,"G5 DESK_V3_CLIPBOARD");
_Static_assert(DESK_V3_CLIPBOARD_EVENT==81u,"G5 DESK_V3_CLIPBOARD_EVENT");
_Static_assert(DESK_CLIP_QUERY==1u,"G5 DESK_CLIP_QUERY");
_Static_assert(DESK_CLIP_EMPTY==2u,"G5 DESK_CLIP_EMPTY");
_Static_assert(DESK_CLIP_PUT==3u,"G5 DESK_CLIP_PUT");
_Static_assert(DESK_CLIP_CLOSE==4u,"G5 DESK_CLIP_CLOSE");
_Static_assert(DESK_CLIP_GET==5u,"G5 DESK_CLIP_GET");
_Static_assert(DESK_CLIP_WATCH==6u,"G5 DESK_CLIP_WATCH");
_Static_assert(DESK_CLIP_REGISTER==7u,"G5 DESK_CLIP_REGISTER");
_Static_assert(DESK_CLIP_NAME==8u,"G5 DESK_CLIP_NAME");
_Static_assert(DESK_CLIP_OPEN==9u,"G5 DESK_CLIP_OPEN");
_Static_assert(DESK_CLIP_RELEASE==10u,"G5 DESK_CLIP_RELEASE");
_Static_assert(DESK_CLIP_REPLY==1u,"G5 DESK_CLIP_REPLY");
_Static_assert(DESK_CLIP_RENDER==2u,"G5 DESK_CLIP_RENDER");
_Static_assert(DESK_CLIP_CHANGED==3u,"G5 DESK_CLIP_CHANGED");
_Static_assert(DESK_CLIP_DESTROY==4u,"G5 DESK_CLIP_DESTROY");
_Static_assert(DESK_CLIP_DELAYED==1u,"G5 DESK_CLIP_DELAYED");
_Static_assert(DESK_CLIP_RENDERED==2u,"G5 DESK_CLIP_RENDERED");
_Static_assert(DESK_CLIP_RENDERING==4u,"fx-explorerperf round 4 DESK_CLIP_RENDERING");
_Static_assert(DESK_CLIP_WAIT==6u,"fx-explorerperf round 4 DESK_CLIP_WAIT");
_Static_assert(DESK_CLIP_OWNER==1u,"G5 DESK_CLIP_OWNER");
_Static_assert(DESK_CLIP_MINE==2u,"G5 DESK_CLIP_MINE");
_Static_assert(DESK_CLIP_NAME_MAX==127u,"G5 DESK_CLIP_NAME_MAX");
_Static_assert(DESK_CLIP_LIST_MAX==48u,"G5 DESK_CLIP_LIST_MAX");
_Static_assert(DESK_CLIP_FORMATS_MAX==32u,"G5 DESK_CLIP_FORMATS_MAX");
_Static_assert(DESK_CLIP_NAMES_MAX==256u,"G5 DESK_CLIP_NAMES_MAX");
_Static_assert(DESK_CLIP_ITEM_MAX==16777216u,"G5 DESK_CLIP_ITEM_MAX");
_Static_assert(DESK_CLIP_BYTES_MAX==16777216u,"G5 DESK_CLIP_BYTES_MAX");
_Static_assert(DESK_CLIP_RENDER_NS==30000000000ull,"fx-explorerperf round 5 DESK_CLIP_RENDER_NS (Windows' 30 s)");
_Static_assert(DESK_CLIP_REPLY_NS==3000000000ull,"fx-explorerperf round 5 DESK_CLIP_REPLY_NS");
_Static_assert(DESK_CLIP_GET_REPLY_NS==33000000000ull,"fx-explorerperf round 5 DESK_CLIP_GET_REPLY_NS");
_Static_assert(DESK_CF_TEXT==1u,"G5 DESK_CF_TEXT");
_Static_assert(DESK_CF_BITMAP==2u,"G5 DESK_CF_BITMAP");
_Static_assert(DESK_CF_METAFILEPICT==3u,"G5 DESK_CF_METAFILEPICT");
_Static_assert(DESK_CF_SYLK==4u,"G5 DESK_CF_SYLK");
_Static_assert(DESK_CF_DIF==5u,"G5 DESK_CF_DIF");
_Static_assert(DESK_CF_TIFF==6u,"G5 DESK_CF_TIFF");
_Static_assert(DESK_CF_OEMTEXT==7u,"G5 DESK_CF_OEMTEXT");
_Static_assert(DESK_CF_DIB==8u,"G5 DESK_CF_DIB");
_Static_assert(DESK_CF_PALETTE==9u,"G5 DESK_CF_PALETTE");
_Static_assert(DESK_CF_PENDATA==10u,"G5 DESK_CF_PENDATA");
_Static_assert(DESK_CF_RIFF==11u,"G5 DESK_CF_RIFF");
_Static_assert(DESK_CF_WAVE==12u,"G5 DESK_CF_WAVE");
_Static_assert(DESK_CF_UNICODETEXT==13u,"G5 DESK_CF_UNICODETEXT");
_Static_assert(DESK_CF_ENHMETAFILE==14u,"G5 DESK_CF_ENHMETAFILE");
_Static_assert(DESK_CF_HDROP==15u,"G5 DESK_CF_HDROP");
_Static_assert(DESK_CF_LOCALE==16u,"G5 DESK_CF_LOCALE");
_Static_assert(DESK_CF_DIBV5==17u,"G5 DESK_CF_DIBV5");
_Static_assert(DESK_CF_OWNERDISPLAY==128u,"G5 DESK_CF_OWNERDISPLAY");
_Static_assert(DESK_CF_DSPTEXT==129u,"G5 DESK_CF_DSPTEXT");
_Static_assert(DESK_CF_PRIVATEFIRST==512u,"G5 DESK_CF_PRIVATEFIRST");
_Static_assert(DESK_CF_PRIVATELAST==767u,"G5 DESK_CF_PRIVATELAST");
_Static_assert(DESK_CF_REGISTERED==49152u,"G5 DESK_CF_REGISTERED");
_Static_assert(sizeof(DESK_CLIP_PREFERRED_DROPEFFECT)==21,"Preferred DropEffect name size");
_Static_assert(sizeof(struct desk_clip_wire)==232 && _Alignof(struct desk_clip_wire)==4,"clipboard decoded record");
_Static_assert(__builtin_offsetof(struct desk_clip_wire,serial)==0,"clipboard serial");
_Static_assert(__builtin_offsetof(struct desk_clip_wire,op)==4,"clipboard op");
_Static_assert(__builtin_offsetof(struct desk_clip_wire,kind)==8,"clipboard kind");
_Static_assert(__builtin_offsetof(struct desk_clip_wire,format)==12,"clipboard format");
_Static_assert(__builtin_offsetof(struct desk_clip_wire,flags)==16,"clipboard flags");
_Static_assert(__builtin_offsetof(struct desk_clip_wire,bytes)==20,"clipboard bytes");
_Static_assert(__builtin_offsetof(struct desk_clip_wire,token)==24,"clipboard token");
_Static_assert(__builtin_offsetof(struct desk_clip_wire,sequence)==28,"clipboard sequence");
_Static_assert(__builtin_offsetof(struct desk_clip_wire,count)==32,"clipboard count");
_Static_assert(__builtin_offsetof(struct desk_clip_wire,result)==36,"clipboard result");
_Static_assert(__builtin_offsetof(struct desk_clip_wire,formats)==40,"clipboard formats");
_Static_assert(__builtin_offsetof(struct desk_clip_wire,name)==40,"clipboard name");
_Static_assert(__builtin_offsetof(struct desk_packet,clipboard_fd)==__builtin_offsetof(struct desk_packet,clip)+232,"clipboard attachment slot");
#include "../../sdk/libdisk/include/libdisk.h"
_Static_assert(DISK_SLOTS==16u,"all ATA slots exposed");
_Static_assert(DISK_REFUSE_CONTROLLER==9,"unsafe disk refusal");
#include "../../sdk/libsetup/include/setup_txn.h"
_Static_assert(SETUP_DISK_SLOT_BASE==16,"explicit destination selector base");
_Static_assert(SETUP_TXN_VERSION==3u,"Setup interface version");
_Static_assert(SETUP_ERASED_MAX==16u,"Setup preview capacity");
#if defined(__i386__)
_Static_assert(sizeof(struct disk_identity)==144,"disk identity with topology");
#define DISK_ID_OFFSET(f,o) _Static_assert(__builtin_offsetof(struct disk_identity,f)==o,"disk identity " #f)
DISK_ID_OFFSET(controller,116);
DISK_ID_OFFSET(hardware,120);
DISK_ID_OFFSET(channel,124);
DISK_ID_OFFSET(unit,128);
DISK_ID_OFFSET(taskfile,132);
DISK_ID_OFFSET(control,136);
DISK_ID_OFFSET(generation,140);
#undef DISK_ID_OFFSET
_Static_assert(sizeof(struct setup_erased_partition)==32,"Setup erased record");
_Static_assert(_Alignof(struct setup_erased_partition)==4,"Setup erased alignment");
_Static_assert(sizeof(struct setup_plan)==1216,"Setup plan version 3 (sec-user-02 provisioning seed, fx-l10n language in the answers)");
#define SETUP_OFFSET(field, expected) _Static_assert(__builtin_offsetof(struct setup_plan,field)==expected,"Setup plan " #field)
SETUP_OFFSET(version,0);
SETUP_OFFSET(disk,4);
SETUP_OFFSET(erased_partitions,108);
SETUP_OFFSET(erased_total,112);
SETUP_OFFSET(erased,116);
SETUP_OFFSET(partition_start,628);
SETUP_OFFSET(partition_count,636);
SETUP_OFFSET(required_bytes,644);
SETUP_OFFSET(payload_bytes,652);
SETUP_OFFSET(overhead_bytes,660);
SETUP_OFFSET(reserve_bytes,668);
SETUP_OFFSET(free_after_bytes,676);
SETUP_OFFSET(components,684);
SETUP_OFFSET(answers,688);
SETUP_OFFSET(source_image_sha,1080);
SETUP_OFFSET(source_iso_sha,1145);
SETUP_OFFSET(destination_disk,1212);
_Static_assert(__builtin_offsetof(struct setup_erased_partition,type)==0,"erased type");
_Static_assert(__builtin_offsetof(struct setup_erased_partition,start)==4,"erased start");
_Static_assert(__builtin_offsetof(struct setup_erased_partition,count)==12,"erased count");
_Static_assert(__builtin_offsetof(struct setup_erased_partition,label)==20,"erased label");
#undef SETUP_OFFSET
#endif

_Static_assert(CP_MULTIMEDIA==15 && CP_USERS==16 && CP_PASSWORDS==17 && CP_REGIONAL==18,
               "integration Control Panel page IDs");
_Static_assert(CP_INTERNET==19,"G26 appended Internet page");
_Static_assert(CP_ADDHW==20 && CP_ACCESS==21 && CP_TASKBAR==22,
               "G30 Add New Hardware, G25 Accessibility and G20 Taskbar pages appended after Internet");
_Static_assert(CP_MODEMS==23 && CP_TELEPHONY==24,"fx-tapi Modems and Telephony pages appended after Taskbar");
_Static_assert(CP_NOTIFICATIONS==25,"fx-notify Notifications page appended after Telephony");
_Static_assert(CP_DESKTOP_THEMES==26,"fx-cpia Desktop Themes page");
_Static_assert(CP_VISUAL_EFFECTS==27,"fx-cpia Visual Effects page");
_Static_assert(CP_DESKTOP_WEB==28,"fx-cpia Desktop Web page");
_Static_assert(CP_PRINTERS_PAGE==29,"fx-cpia Printers launch page");
_Static_assert(CP_PERFORMANCE==30 && CP_DEFAULT_PROGRAMS==31 && CP_ACCESS_WIZARD==32,
               "settings navigation routes appended after Printers");
_Static_assert(CP_PAGES==35,"settings page count, existing IDs unchanged");
_Static_assert(CP_CAT_APPEARANCE==0 && CP_CAT_HARDWARE==1 && CP_CAT_CONNECTIONS==2 && CP_CAT_ACCOUNTS==3,"fx-cpia category order");
_Static_assert(CP_CAT_TIME==4 && CP_CAT_ACCESS==5 && CP_CAT_PROGRAMS==6 && CP_CAT_SYSTEM==7 && CP_CATEGORIES==8,"fx-cpia category count");


_Static_assert(DESK_INPUT_SETTINGS==83 && DESK_INPUT_STATE==84,"G12 input protocol");
_Static_assert(DESK_INPUT_LEGACY_VALUES==21,"fx-bc-acc1 input values");
_Static_assert(DESK_INPUT_LAYOUT==1 && DESK_INPUT_DELAY==2 && DESK_INPUT_SPEED==3 &&
    DESK_INPUT_BLINK==4 && DESK_INPUT_SWAP==5 && DESK_INPUT_TRAILS==6 &&
    DESK_INPUT_WHEEL==7 && DESK_INPUT_SCHEME==8 && DESK_INPUT_MOUSE_SPEED==9 &&
    DESK_INPUT_DOUBLE_CLICK==10 && DESK_INPUT_TOGGLE==11,"G12 setting keys");
_Static_assert(sizeof(((struct desk_packet *)0)->input_settings)==148,"fx-bc-acc1 snapshot payload");
_Static_assert(DESK_INPUT_INSTALLED==12 && DESK_INPUT_DEFAULT_LAYOUT==13 && DESK_INPUT_INDICATOR==14,"fx-layouts setting keys");
_Static_assert(DESK_INPUT_SHOW_SOUNDS==15,"fx-bc-acc1 ShowSounds key");
_Static_assert(DESK_INPUT_SENTRY==16,"fx-bc-acc1 SoundSentry flags key");
_Static_assert(DESK_INPUT_SENTRY_EFFECT==17,"fx-bc-acc1 SoundSentry window effect key");
_Static_assert(DESK_INPUT_SENTRY_DOS==18,"fx-bc-acc1 SoundSentry full-screen effect key");
_Static_assert(DESK_INPUT_SERIAL==19,"fx-bc-acc1 SerialKeys flags key");
_Static_assert(DESK_INPUT_SERIAL_PORT==20,"fx-bc-acc1 SerialKeys port key");
_Static_assert(DESK_INPUT_SERIAL_BAUD==21,"fx-bc-acc1 SerialKeys baud key");
#include "../../apps/desktop/settings.h"
_Static_assert(CFG_KEYS_US==0,"fx-layouts US ID");
_Static_assert(CFG_KEYS_IT==1,"fx-layouts IT ID");
_Static_assert(CFG_KEYS_GB==2,"fx-layouts GB ID");
_Static_assert(CFG_KEYS_DE==3,"fx-layouts DE ID");
_Static_assert(CFG_KEYS_FR==4,"fx-layouts FR ID");
_Static_assert(CFG_KEYS_ES==5,"fx-layouts ES ID");
_Static_assert(CFG_KEYS_PT==6,"fx-layouts PT ID");
_Static_assert(CFG_KEYS_CH_DE==7,"fx-layouts CH_DE ID");
_Static_assert(CFG_KEYS_CH_FR==8,"fx-layouts CH_FR ID");
_Static_assert(CFG_KEYS_BE==9,"fx-layouts BE ID");
_Static_assert(CFG_KEYS_NL==10,"fx-layouts NL ID");
_Static_assert(CFG_KEYS_SE==11,"fx-layouts SE ID");
_Static_assert(CFG_KEYS_NO==12,"fx-layouts NO ID");
_Static_assert(CFG_KEYS_DK==13,"fx-layouts DK ID");
_Static_assert(CFG_KEYS_FI==14,"fx-layouts FI ID");
_Static_assert(CFG_KEYS_CA_FR==15,"fx-layouts CA_FR ID");
_Static_assert(CFG_KEYS_LATAM==16,"fx-layouts LATAM ID");
_Static_assert(CFG_KEYS_BR==17,"fx-layouts BR ID");
_Static_assert(CFG_KEYS_US_INTL==18,"fx-layouts US_INTL ID");
#include "../../apps/libdeskui/keymap.h"
_Static_assert(DU_LAYOUT_US==0,"fx-layouts native US ID");
_Static_assert(DU_LAYOUT_IT==1,"fx-layouts native IT ID");
_Static_assert(DU_LAYOUT_GB==2,"fx-layouts native GB ID");
_Static_assert(DU_LAYOUT_DE==3,"fx-layouts native DE ID");
_Static_assert(DU_LAYOUT_FR==4,"fx-layouts native FR ID");
_Static_assert(DU_LAYOUT_ES==5,"fx-layouts native ES ID");
_Static_assert(DU_LAYOUT_PT==6,"fx-layouts native PT ID");
_Static_assert(DU_LAYOUT_CH_DE==7,"fx-layouts native CH_DE ID");
_Static_assert(DU_LAYOUT_CH_FR==8,"fx-layouts native CH_FR ID");
_Static_assert(DU_LAYOUT_BE==9,"fx-layouts native BE ID");
_Static_assert(DU_LAYOUT_NL==10,"fx-layouts native NL ID");
_Static_assert(DU_LAYOUT_SE==11,"fx-layouts native SE ID");
_Static_assert(DU_LAYOUT_NO==12,"fx-layouts native NO ID");
_Static_assert(DU_LAYOUT_DK==13,"fx-layouts native DK ID");
_Static_assert(DU_LAYOUT_FI==14,"fx-layouts native FI ID");
_Static_assert(DU_LAYOUT_CA_FR==15,"fx-layouts native CA_FR ID");
_Static_assert(DU_LAYOUT_LATAM==16,"fx-layouts native LATAM ID");
_Static_assert(DU_LAYOUT_BR==17,"fx-layouts native BR ID");
_Static_assert(DU_LAYOUT_US_INTL==18,"fx-layouts native US_INTL ID");
_Static_assert(DU_LAYOUT_COUNT==19,"fx-layouts native count");
_Static_assert(CFG_KEYS_COUNT==19 && CFG_KEYS_US==0 && CFG_KEYS_IT==1,"fx-layouts append-only layout IDs");
_Static_assert(CFG_SWITCH_NONE==0 && CFG_SWITCH_ALT_SHIFT==1 && CFG_SWITCH_CTRL_SHIFT==2,"fx-layouts switch choices");
struct expectation { const char *key; uint32_t native, expected; };
_Static_assert(CIUKI_COM_UNKNOWN==0 && CIUKI_COM_8250==1 && CIUKI_COM_16450==2 &&
    CIUKI_COM_16550==3 && CIUKI_COM_16550A==4 && CIUKI_COM_16650==5 && CIUKI_COM_16750==6,"COM chip codes");
_Static_assert(CIUKI_COM_BDA==1 && CIUKI_COM_PNP==2 && CIUKI_COM_PCI==3 && CIUKI_COM_PCCARD==4,"COM origins"); /* fx-cardbus round 2: PCCARD */
_Static_assert(CIUKI_COM_PARITY_NONE==0 && CIUKI_COM_PARITY_ODD==1 && CIUKI_COM_PARITY_EVEN==2 &&
    CIUKI_COM_PARITY_MARK==3 && CIUKI_COM_PARITY_SPACE==4,"COM parity codes");
/* The operation-specific union is not enumerated recursively by the JSON
 * extractor; check these literal offsets in both the -m32 compile and host. */
_Static_assert(__builtin_offsetof(struct ciuki_dosvm_command,wait.timeout_ms)==72,"DOSVM timeout ABI");
_Static_assert(__builtin_offsetof(struct ciuki_dosvm_command,wait.frame_ms)==76,"DOSVM frame ABI");
_Static_assert(__builtin_offsetof(struct ciuki_dosvm_command,wait.events)==80,"DOSVM events ABI");
_Static_assert(__builtin_offsetof(struct ciuki_dosvm_command,wait.reserved)==84,"DOSVM wait reserved ABI");
_Static_assert(__builtin_offsetof(struct ciuki_dosvm_command,presentation.redraw)==80,"DOSVM redraw ABI");
_Static_assert(__builtin_offsetof(struct ciuki_dosvm_command,presentation.flags)==84,"DOSVM row opt-in ABI");
_Static_assert(__builtin_offsetof(struct ciuki_dosvm_command,scanlines.bits)==72,"DOSVM row output ABI");
_Static_assert(sizeof(((struct ciuki_dosvm_command *)0)->scanlines)==64,"DOSVM row tail ABI");
_Static_assert(DESK_SETTINGS_SAVER_PREVIEW==10u,"G10 settings request");
_Static_assert(__builtin_offsetof(struct ciuki_dosvm_command,text_chunk)==72,"DOSVM text tail ABI");
_Static_assert(__builtin_offsetof(struct ciuki_dosvm_command,policy)==72,"DOSVM policy ABI");
_Static_assert(sizeof(((struct ciuki_audio_endpoint *)0)->name)==64,"endpoint name extent");
_Static_assert(DESK_TOUCHPAD_QUERY==104u && DESK_TOUCHPAD_RESULT==105u,"touchpad broker opcodes");
static const struct expectation expectations[] = {
    {"constant.MIXER_ENUM_ENDPOINT", MIXER_ENUM_ENDPOINT, 0x420bu},
    {"constant.MIXER_GET_DEFAULTS", MIXER_GET_DEFAULTS, 0x420cu},
    {"constant.MIXER_SET_DEFAULTS", MIXER_SET_DEFAULTS, 0x420du},
    {"constant.CIUKI_ENDPOINT_PLAYBACK", CIUKI_ENDPOINT_PLAYBACK, 0u},
    {"constant.CIUKI_ENDPOINT_CAPTURE", CIUKI_ENDPOINT_CAPTURE, 1u},
    {"constant.CIUKI_ENDPOINT_MIDI", CIUKI_ENDPOINT_MIDI, 2u},
    {"constant.CIUKI_ENDPOINT_GAIN", CIUKI_ENDPOINT_GAIN, 1u},
    {"constant.INPUT_TOUCHPAD_GET", INPUT_TOUCHPAD_GET, 0x4906u},
    {"constant.INPUT_POINTER_GET", INPUT_POINTER_GET, 0x4908u},
    {"constant.INPUT_POINTER_SET", INPUT_POINTER_SET, 0x4909u},
    {"sizeof.ciuki_pointer_position", sizeof(struct ciuki_pointer_position), 16u},
    {"alignof.ciuki_pointer_position", _Alignof(struct ciuki_pointer_position), 4u},
    {"offsetof.ciuki_pointer_position.size", __builtin_offsetof(struct ciuki_pointer_position,size), 0u},
    {"offsetof.ciuki_pointer_position.generation", __builtin_offsetof(struct ciuki_pointer_position,generation), 4u},
    {"offsetof.ciuki_pointer_position.x", __builtin_offsetof(struct ciuki_pointer_position,x), 8u},
    {"offsetof.ciuki_pointer_position.y", __builtin_offsetof(struct ciuki_pointer_position,y), 12u},
    {"constant.INPUT_POINTER_TRACK", INPUT_POINTER_TRACK, 0x490Bu},
    {"constant.CIUKI_POINTER_TRACK_ARMED", CIUKI_POINTER_TRACK_ARMED, 1u},
    {"constant.CIUKI_CURSOR_SET_SHOW", CIUKI_CURSOR_SET_SHOW, 1u},
    {"constant.CIUKI_POINTER_TRACK_CLIP", CIUKI_POINTER_TRACK_CLIP, 2u},
    {"constant.CIUKI_POINTER_TRACK_MAP", CIUKI_POINTER_TRACK_MAP, 4u},   /* fx-gamecursor2 */
    {"constant.CIUKI_POINTER_TRACK_V1_SIZE", CIUKI_POINTER_TRACK_V1_SIZE, 60u},
    {"offsetof.ciuki_pointer_track.threshold1", __builtin_offsetof(struct ciuki_pointer_track,threshold1), 92u},
    {"offsetof.ciuki_pointer_track.threshold2", __builtin_offsetof(struct ciuki_pointer_track,threshold2), 96u},
    {"offsetof.ciuki_pointer_track.acceleration", __builtin_offsetof(struct ciuki_pointer_track,acceleration), 100u},
    {"constant.CIUKI_POINTER_TRACK_V2_SIZE", CIUKI_POINTER_TRACK_V2_SIZE, 92u},
    {"sizeof.ciuki_pointer_track", sizeof(struct ciuki_pointer_track), 104u},
    {"alignof.ciuki_pointer_track", _Alignof(struct ciuki_pointer_track), 4u},
    {"offsetof.ciuki_pointer_track.size", __builtin_offsetof(struct ciuki_pointer_track,size), 0u},
    {"offsetof.ciuki_pointer_track.generation", __builtin_offsetof(struct ciuki_pointer_track,generation), 4u},
    {"offsetof.ciuki_pointer_track.flags", __builtin_offsetof(struct ciuki_pointer_track,flags), 8u},
    {"offsetof.ciuki_pointer_track.sequence", __builtin_offsetof(struct ciuki_pointer_track,sequence), 12u},
    {"offsetof.ciuki_pointer_track.x", __builtin_offsetof(struct ciuki_pointer_track,x), 16u},
    {"offsetof.ciuki_pointer_track.y", __builtin_offsetof(struct ciuki_pointer_track,y), 20u},
    {"offsetof.ciuki_pointer_track.rx", __builtin_offsetof(struct ciuki_pointer_track,rx), 24u},
    {"offsetof.ciuki_pointer_track.ry", __builtin_offsetof(struct ciuki_pointer_track,ry), 28u},
    {"offsetof.ciuki_pointer_track.hot_x", __builtin_offsetof(struct ciuki_pointer_track,hot_x), 32u},
    {"offsetof.ciuki_pointer_track.hot_y", __builtin_offsetof(struct ciuki_pointer_track,hot_y), 36u},
    {"offsetof.ciuki_pointer_track.speed", __builtin_offsetof(struct ciuki_pointer_track,speed), 40u},
    {"offsetof.ciuki_pointer_track.clip_x", __builtin_offsetof(struct ciuki_pointer_track,clip_x), 44u},
    {"offsetof.ciuki_pointer_track.clip_y", __builtin_offsetof(struct ciuki_pointer_track,clip_y), 48u},
    {"offsetof.ciuki_pointer_track.clip_w", __builtin_offsetof(struct ciuki_pointer_track,clip_w), 52u},
    {"offsetof.ciuki_pointer_track.clip_h", __builtin_offsetof(struct ciuki_pointer_track,clip_h), 56u},
    {"offsetof.ciuki_pointer_track.map_x", __builtin_offsetof(struct ciuki_pointer_track,map_x), 60u},
    {"offsetof.ciuki_pointer_track.map_y", __builtin_offsetof(struct ciuki_pointer_track,map_y), 64u},
    {"offsetof.ciuki_pointer_track.origin_x", __builtin_offsetof(struct ciuki_pointer_track,origin_x), 68u},
    {"offsetof.ciuki_pointer_track.origin_y", __builtin_offsetof(struct ciuki_pointer_track,origin_y), 72u},
    {"offsetof.ciuki_pointer_track.divisor", __builtin_offsetof(struct ciuki_pointer_track,divisor), 76u},
    {"offsetof.ciuki_pointer_track.scale", __builtin_offsetof(struct ciuki_pointer_track,scale), 80u},
    {"offsetof.ciuki_pointer_track.space_width", __builtin_offsetof(struct ciuki_pointer_track,space_width), 84u},
    {"offsetof.ciuki_pointer_track.space_height", __builtin_offsetof(struct ciuki_pointer_track,space_height), 88u},
    /* fx-dinputdirect: mouse input routed to the full-screen lease holder. */
    {"constant.INPUT_LEASE_ROUTE", INPUT_LEASE_ROUTE, 0x490Cu},
    {"constant.CIUKI_INPUT_LEASE_FD", (uint32_t)CIUKI_INPUT_LEASE_FD, 0xfffffffeu},
    {"constant.CIUKI_INPUT_LEASE_COVER_FD", (uint32_t)CIUKI_INPUT_LEASE_COVER_FD, 0xfffffffdu},
    {"constant.CIUKI_INPUT_SOURCE_LEASE", CIUKI_INPUT_SOURCE_LEASE, 7u},
    {"constant.CIUKI_INPUT_LEASE_ARM", CIUKI_INPUT_LEASE_ARM, 1u},
    {"constant.CIUKI_INPUT_LEASE_RELATIVE", CIUKI_INPUT_LEASE_RELATIVE, 2u},
    {"constant.CIUKI_INPUT_LEASE_CLIP", CIUKI_INPUT_LEASE_CLIP, 4u},
    {"constant.CIUKI_INPUT_LEASE_SWAP", CIUKI_INPUT_LEASE_SWAP, 8u},
    {"constant.CIUKI_INPUT_LEASE_COVER", CIUKI_INPUT_LEASE_COVER, 16u},
    {"offsetof.ciuki_input_lease.threshold1", __builtin_offsetof(struct ciuki_input_lease,threshold1), 84u},
    {"offsetof.ciuki_input_lease.threshold2", __builtin_offsetof(struct ciuki_input_lease,threshold2), 88u},
    {"offsetof.ciuki_input_lease.acceleration", __builtin_offsetof(struct ciuki_input_lease,acceleration), 92u},
    {"constant.CIUKI_INPUT_LEASE_V1_SIZE", CIUKI_INPUT_LEASE_V1_SIZE, 84u},
    {"sizeof.ciuki_input_lease", sizeof(struct ciuki_input_lease), 96u},
    {"alignof.ciuki_input_lease", _Alignof(struct ciuki_input_lease), 4u},
    {"offsetof.ciuki_input_lease.size", __builtin_offsetof(struct ciuki_input_lease,size), 0u},
    {"offsetof.ciuki_input_lease.flags", __builtin_offsetof(struct ciuki_input_lease,flags), 4u},
    {"offsetof.ciuki_input_lease.holder", __builtin_offsetof(struct ciuki_input_lease,holder), 8u},
    {"offsetof.ciuki_input_lease.buttons", __builtin_offsetof(struct ciuki_input_lease,buttons), 12u},
    {"offsetof.ciuki_input_lease.x", __builtin_offsetof(struct ciuki_input_lease,x), 16u},
    {"offsetof.ciuki_input_lease.y", __builtin_offsetof(struct ciuki_input_lease,y), 20u},
    {"offsetof.ciuki_input_lease.rx", __builtin_offsetof(struct ciuki_input_lease,rx), 24u},
    {"offsetof.ciuki_input_lease.ry", __builtin_offsetof(struct ciuki_input_lease,ry), 28u},
    {"offsetof.ciuki_input_lease.width", __builtin_offsetof(struct ciuki_input_lease,width), 32u},
    {"offsetof.ciuki_input_lease.height", __builtin_offsetof(struct ciuki_input_lease,height), 36u},
    {"offsetof.ciuki_input_lease.speed", __builtin_offsetof(struct ciuki_input_lease,speed), 40u},
    {"offsetof.ciuki_input_lease.clip_x", __builtin_offsetof(struct ciuki_input_lease,clip_x), 44u},
    {"offsetof.ciuki_input_lease.clip_y", __builtin_offsetof(struct ciuki_input_lease,clip_y), 48u},
    {"offsetof.ciuki_input_lease.clip_w", __builtin_offsetof(struct ciuki_input_lease,clip_w), 52u},
    {"offsetof.ciuki_input_lease.clip_h", __builtin_offsetof(struct ciuki_input_lease,clip_h), 56u},
    {"offsetof.ciuki_input_lease.origin_x", __builtin_offsetof(struct ciuki_input_lease,origin_x), 60u},
    {"offsetof.ciuki_input_lease.origin_y", __builtin_offsetof(struct ciuki_input_lease,origin_y), 64u},
    {"offsetof.ciuki_input_lease.scale", __builtin_offsetof(struct ciuki_input_lease,scale), 68u},
    {"offsetof.ciuki_input_lease.delivered", __builtin_offsetof(struct ciuki_input_lease,delivered), 72u},
    {"offsetof.ciuki_input_lease.lost", __builtin_offsetof(struct ciuki_input_lease,lost), 76u},
    {"offsetof.ciuki_input_lease.window", __builtin_offsetof(struct ciuki_input_lease,window), 80u},
    /* fx-wormsmouse: the routed cursor position for USER's GetCursorPos/SetCursorPos. */
    {"constant.CIUKI_INPUT_LEASE_CURSOR_FD", (uint32_t)CIUKI_INPUT_LEASE_CURSOR_FD, 0xfffffffcu},
    {"constant.CIUKI_INPUT_LEASE_CURSOR_WARP", CIUKI_INPUT_LEASE_CURSOR_WARP, 1u},
    {"sizeof.ciuki_input_lease_cursor", sizeof(struct ciuki_input_lease_cursor), 24u},
    {"alignof.ciuki_input_lease_cursor", _Alignof(struct ciuki_input_lease_cursor), 4u},
    {"offsetof.ciuki_input_lease_cursor.size", __builtin_offsetof(struct ciuki_input_lease_cursor,size), 0u},
    {"offsetof.ciuki_input_lease_cursor.flags", __builtin_offsetof(struct ciuki_input_lease_cursor,flags), 4u},
    {"offsetof.ciuki_input_lease_cursor.x", __builtin_offsetof(struct ciuki_input_lease_cursor,x), 8u},
    {"offsetof.ciuki_input_lease_cursor.y", __builtin_offsetof(struct ciuki_input_lease_cursor,y), 12u},
    {"offsetof.ciuki_input_lease_cursor.window", __builtin_offsetof(struct ciuki_input_lease_cursor,window), 16u},
    {"offsetof.ciuki_input_lease_cursor.sequence", __builtin_offsetof(struct ciuki_input_lease_cursor,sequence), 20u},
    {"constant.INPUT_TOUCHPAD_SET", INPUT_TOUCHPAD_SET, 0x4907u},
    {"sizeof.ciuki_audio_endpoint", sizeof(struct ciuki_audio_endpoint), 96u},
    {"alignof.ciuki_audio_endpoint", _Alignof(struct ciuki_audio_endpoint), 4u},
    {"offsetof.ciuki_audio_endpoint.version", __builtin_offsetof(struct ciuki_audio_endpoint, version), 0u},
    {"offsetof.ciuki_audio_endpoint.size", __builtin_offsetof(struct ciuki_audio_endpoint, size), 4u},
    {"offsetof.ciuki_audio_endpoint.role", __builtin_offsetof(struct ciuki_audio_endpoint, role), 8u},
    {"offsetof.ciuki_audio_endpoint.index", __builtin_offsetof(struct ciuki_audio_endpoint, index), 12u},
    {"offsetof.ciuki_audio_endpoint.identity", __builtin_offsetof(struct ciuki_audio_endpoint, identity), 16u},
    {"offsetof.ciuki_audio_endpoint.source", __builtin_offsetof(struct ciuki_audio_endpoint, source), 20u},
    {"offsetof.ciuki_audio_endpoint.flags", __builtin_offsetof(struct ciuki_audio_endpoint, flags), 24u},
    {"offsetof.ciuki_audio_endpoint.selected", __builtin_offsetof(struct ciuki_audio_endpoint, selected), 28u},
    {"offsetof.ciuki_audio_endpoint.name", __builtin_offsetof(struct ciuki_audio_endpoint, name), 32u},
    {"sizeof.ciuki_audio_defaults", sizeof(struct ciuki_audio_defaults), 24u},
    {"alignof.ciuki_audio_defaults", _Alignof(struct ciuki_audio_defaults), 4u},
    {"offsetof.ciuki_audio_defaults.version", __builtin_offsetof(struct ciuki_audio_defaults, version), 0u},
    {"offsetof.ciuki_audio_defaults.size", __builtin_offsetof(struct ciuki_audio_defaults, size), 4u},
    {"offsetof.ciuki_audio_defaults.playback", __builtin_offsetof(struct ciuki_audio_defaults, playback), 8u},
    {"offsetof.ciuki_audio_defaults.capture", __builtin_offsetof(struct ciuki_audio_defaults, capture), 12u},
    {"offsetof.ciuki_audio_defaults.midi", __builtin_offsetof(struct ciuki_audio_defaults, midi), 16u},
    {"offsetof.ciuki_audio_defaults.reserved", __builtin_offsetof(struct ciuki_audio_defaults, reserved), 20u},
    {"sizeof.ciuki_touchpad_settings", sizeof(struct ciuki_touchpad_settings), 24u},
    {"alignof.ciuki_touchpad_settings", _Alignof(struct ciuki_touchpad_settings), 4u},
    {"offsetof.ciuki_touchpad_settings.version", __builtin_offsetof(struct ciuki_touchpad_settings, version), 0u},
    {"offsetof.ciuki_touchpad_settings.size", __builtin_offsetof(struct ciuki_touchpad_settings, size), 4u},
    {"offsetof.ciuki_touchpad_settings.tapping", __builtin_offsetof(struct ciuki_touchpad_settings, tapping), 8u},
    {"offsetof.ciuki_touchpad_settings.scrolling", __builtin_offsetof(struct ciuki_touchpad_settings, scrolling), 12u},
    {"offsetof.ciuki_touchpad_settings.supported", __builtin_offsetof(struct ciuki_touchpad_settings, supported), 16u},
    {"offsetof.ciuki_touchpad_settings.reserved", __builtin_offsetof(struct ciuki_touchpad_settings, reserved), 20u},
    {"constant.CIUKI_RECOVERY_FONT", CIUKI_RECOVERY_FONT, 11u},
    {"constant.CIUKI_SYSTEM_FONT_VERSION", CIUKI_SYSTEM_FONT_VERSION, 1u},
    {"constant.CIUKI_SYSTEM_FONT_INSTALL", CIUKI_SYSTEM_FONT_INSTALL, 1u},
    {"constant.CIUKI_SYSTEM_FONT_CHECK", CIUKI_SYSTEM_FONT_CHECK, 2u},
    {"constant.CIUKI_SYSTEM_FONT_REMOVE", CIUKI_SYSTEM_FONT_REMOVE, 3u},
    {"constant.CIUKI_SYSTEM_FONT_NOTIFY", CIUKI_SYSTEM_FONT_NOTIFY, 4u},
    {"constant.CIUKI_SYSTEM_FONT_AUTHORIZE", CIUKI_SYSTEM_FONT_AUTHORIZE, 5u},
    {"constant.CIUKI_SYSTEM_FONT_PATH", CIUKI_SYSTEM_FONT_PATH, 260u},
    {"constant.CIUKI_SYSTEM_FONT_MAX", CIUKI_SYSTEM_FONT_MAX, 16777216u},
    {"constant.CIUKI_SYSTEM_FONT_PENDING", CIUKI_SYSTEM_FONT_PENDING, 2u},
    {"constant.CIUKI_SYSTEM_SHELL_PENDING", CIUKI_SYSTEM_SHELL_PENDING, 4u},
    {"sizeof.ciuki_system_font", sizeof(struct ciuki_system_font), 404u},
    {"alignof.ciuki_system_font", _Alignof(struct ciuki_system_font), 4u},
    {"offsetof.ciuki_system_font.version", __builtin_offsetof(struct ciuki_system_font, version), 0u},
    {"offsetof.ciuki_system_font.size", __builtin_offsetof(struct ciuki_system_font, size), 4u},
    {"offsetof.ciuki_system_font.action", __builtin_offsetof(struct ciuki_system_font, action), 8u},
    {"offsetof.ciuki_system_font.reserved", __builtin_offsetof(struct ciuki_system_font, reserved), 12u},
    {"offsetof.ciuki_system_font.source", __builtin_offsetof(struct ciuki_system_font, source), 16u},
    {"offsetof.ciuki_system_font.leaf", __builtin_offsetof(struct ciuki_system_font, leaf), 276u},
    {"constant.CIUKI_R3D_TEXTURED", CIUKI_R3D_TEXTURED, 1u},
    {"constant.CIUKI_R3D_CLEAR_COLOR", CIUKI_R3D_CLEAR_COLOR, 2u},
    {"constant.CIUKI_R3D_CLEAR_DEPTH", CIUKI_R3D_CLEAR_DEPTH, 4u},
    {"constant.CIUKI_R3D_DEPTH_TEST", CIUKI_R3D_DEPTH_TEST, 8u},
    {"constant.CIUKI_R3D_DEPTH_WRITE", CIUKI_R3D_DEPTH_WRITE, 16u},
    {"constant.CIUKI_R3D_COPY", CIUKI_R3D_COPY, 32u},
    {"constant.CIUKI_R3D_TEXTURE1", CIUKI_R3D_TEXTURE1, 64u},
    {"constant.CIUKI_R3D_LESS", CIUKI_R3D_LESS, 0u},
    {"constant.CIUKI_R3D_NEVER", CIUKI_R3D_NEVER, 1u},
    {"constant.CIUKI_R3D_ALWAYS", CIUKI_R3D_ALWAYS, 2u},
    {"constant.CIUKI_R3D_EQUAL", CIUKI_R3D_EQUAL, 3u},
    {"constant.CIUKI_R3D_LEQUAL", CIUKI_R3D_LEQUAL, 4u},
    {"constant.CIUKI_R3D_GREATER", CIUKI_R3D_GREATER, 5u},
    {"constant.CIUKI_R3D_NOTEQUAL", CIUKI_R3D_NOTEQUAL, 6u},
    {"constant.CIUKI_R3D_GEQUAL", CIUKI_R3D_GEQUAL, 7u},
    {"constant.CIUKI_R3D_ONE", CIUKI_R3D_ONE, 0u},
    {"constant.CIUKI_R3D_ZERO", CIUKI_R3D_ZERO, 1u},
    {"constant.CIUKI_R3D_SRC_ALPHA", CIUKI_R3D_SRC_ALPHA, 2u},
    {"constant.CIUKI_R3D_INV_SRC_ALPHA", CIUKI_R3D_INV_SRC_ALPHA, 3u},
    {"constant.CIUKI_R3D_DST_COLOR", CIUKI_R3D_DST_COLOR, 4u},
    {"constant.CIUKI_R3D_SRC_COLOR", CIUKI_R3D_SRC_COLOR, 5u},
    {"constant.CIUKI_R3D_INV_DST_COLOR", CIUKI_R3D_INV_DST_COLOR, 6u},
    {"constant.CIUKI_R3D_INV_SRC_COLOR", CIUKI_R3D_INV_SRC_COLOR, 7u},
    {"constant.CIUKI_R3D_DST_ALPHA", CIUKI_R3D_DST_ALPHA, 8u},
    {"constant.CIUKI_R3D_INV_DST_ALPHA", CIUKI_R3D_INV_DST_ALPHA, 9u},
    {"constant.CIUKI_R3D_MODULATE", CIUKI_R3D_MODULATE, 0u},
    {"constant.CIUKI_R3D_REPLACE", CIUKI_R3D_REPLACE, 1u},
    {"constant.CIUKI_R3D_ADD", CIUKI_R3D_ADD, 2u},
    {"constant.CIUKI_R3D_DECAL", CIUKI_R3D_DECAL, 3u},
    {"constant.CIUKI_R3D_NEAREST", CIUKI_R3D_NEAREST, 0u},
    {"constant.CIUKI_R3D_BILINEAR", CIUKI_R3D_BILINEAR, 1u},
    {"constant.CIUKI_R3D_NEAREST_MIP", CIUKI_R3D_NEAREST_MIP, 2u},
    {"constant.CIUKI_R3D_BILINEAR_MIP", CIUKI_R3D_BILINEAR_MIP, 3u},
    {"constant.CIUKI_R3D_TRILINEAR", CIUKI_R3D_TRILINEAR, 4u},
    {"constant.CIUKI_R3D_TEX_ARGB8888", CIUKI_R3D_TEX_ARGB8888, 0u},
    {"constant.CIUKI_R3D_TEX_RGBA8888", CIUKI_R3D_TEX_RGBA8888, 1u},
    {"constant.CIUKI_R3D_TEX_RGB565", CIUKI_R3D_TEX_RGB565, 2u},
    {"constant.CIUKI_R3D_TEX_ARGB4444", CIUKI_R3D_TEX_ARGB4444, 3u},
    {"constant.CIUKI_R3D_TEX_L8", CIUKI_R3D_TEX_L8, 4u},
    {"constant.CIUKI_R3D_TEX_A8", CIUKI_R3D_TEX_A8, 5u},
    {"constant.CIUKI_R3D_RESOURCE_COLOR", CIUKI_R3D_RESOURCE_COLOR, 1u},
    {"constant.CIUKI_R3D_RESOURCE_D16", CIUKI_R3D_RESOURCE_D16, 2u},
    {"constant.CIUKI_R3D_RESOURCE_TEXTURE", CIUKI_R3D_RESOURCE_TEXTURE, 3u},
    {"constant.CIUKI_R3D_RESOURCE_LINEAR_COLOR", CIUKI_R3D_RESOURCE_LINEAR_COLOR, 4u},
    {"constant.CIUKI_R3D_NEAREST_CENTERS", CIUKI_R3D_NEAREST_CENTERS, 4u},
    {"constant.CIUKI_R3D_ALPHA_REF_6BIT", CIUKI_R3D_ALPHA_REF_6BIT, 8u},
    {"constant.W32_RENDER3D", W32_RENDER3D, 514u},
    {"constant.CIUKI_R3D_VERSION", CIUKI_R3D_VERSION, 4u},
    {"constant.CIUKI_R3D_D24S8", CIUKI_R3D_D24S8, 2u},
    {"constant.CIUKI_R3D_RESOURCE_COLOR565", CIUKI_R3D_RESOURCE_COLOR565, 6u},
    {"constant.CIUKI_R3D_RESOURCE_LINEAR565", CIUKI_R3D_RESOURCE_LINEAR565, 7u},
    {"constant.CIUKI_R3D_RESOURCE_D24S8", CIUKI_R3D_RESOURCE_D24S8, 5u},
    {"constant.CIUKI_R3D_STENCIL_TEST", CIUKI_R3D_STENCIL_TEST, 128u},
    {"constant.CIUKI_R3D_CLEAR_STENCIL", CIUKI_R3D_CLEAR_STENCIL, 256u},
    {"constant.CIUKI_R3D_STENCIL_KEEP", CIUKI_R3D_STENCIL_KEEP, 0u},
    {"constant.CIUKI_R3D_STENCIL_ZERO", CIUKI_R3D_STENCIL_ZERO, 1u},
    {"constant.CIUKI_R3D_STENCIL_REPLACE", CIUKI_R3D_STENCIL_REPLACE, 2u},
    {"constant.CIUKI_R3D_STENCIL_INCR", CIUKI_R3D_STENCIL_INCR, 3u},
    {"constant.CIUKI_R3D_STENCIL_DECR", CIUKI_R3D_STENCIL_DECR, 4u},
    {"constant.CIUKI_R3D_STENCIL_INVERT", CIUKI_R3D_STENCIL_INVERT, 5u},
    {"sizeof.ciuki_r3d_stencil", sizeof(struct ciuki_r3d_stencil), 32u},
    {"alignof.ciuki_r3d_stencil", _Alignof(struct ciuki_r3d_stencil), 4u},
    {"offsetof.ciuki_r3d_stencil.function", __builtin_offsetof(struct ciuki_r3d_stencil,function), 0u},
    {"offsetof.ciuki_r3d_stencil.reference", __builtin_offsetof(struct ciuki_r3d_stencil,reference), 4u},
    {"offsetof.ciuki_r3d_stencil.read_mask", __builtin_offsetof(struct ciuki_r3d_stencil,read_mask), 8u},
    {"offsetof.ciuki_r3d_stencil.write_mask", __builtin_offsetof(struct ciuki_r3d_stencil,write_mask), 12u},
    {"offsetof.ciuki_r3d_stencil.fail", __builtin_offsetof(struct ciuki_r3d_stencil,fail), 16u},
    {"offsetof.ciuki_r3d_stencil.zfail", __builtin_offsetof(struct ciuki_r3d_stencil,zfail), 20u},
    {"offsetof.ciuki_r3d_stencil.zpass", __builtin_offsetof(struct ciuki_r3d_stencil,zpass), 24u},
    {"offsetof.ciuki_r3d_stencil.clear", __builtin_offsetof(struct ciuki_r3d_stencil,clear), 28u},
    {"offsetof.ciuki_r3d_draw.stencil", __builtin_offsetof(struct ciuki_r3d_draw,stencil), 28772u},
    {"constant.CIUKI_R3D_SCISSOR", CIUKI_R3D_SCISSOR, 512u},
    {"constant.CIUKI_R3D_TRUSTED_SAMPLING", CIUKI_R3D_TRUSTED_SAMPLING, 16u},
    {"sizeof.ciuki_r3d_scissor", sizeof(struct ciuki_r3d_scissor), 16u},
    {"alignof.ciuki_r3d_scissor", _Alignof(struct ciuki_r3d_scissor), 4u},
    {"offsetof.ciuki_r3d_scissor.x", __builtin_offsetof(struct ciuki_r3d_scissor,x), 0u},
    {"offsetof.ciuki_r3d_scissor.y", __builtin_offsetof(struct ciuki_r3d_scissor,y), 4u},
    {"offsetof.ciuki_r3d_scissor.width", __builtin_offsetof(struct ciuki_r3d_scissor,width), 8u},
    {"offsetof.ciuki_r3d_scissor.height", __builtin_offsetof(struct ciuki_r3d_scissor,height), 12u},
    {"offsetof.ciuki_r3d_draw.scissor", __builtin_offsetof(struct ciuki_r3d_draw,scissor), 28804u},
    {"constant.CIUKI_R3D_QUERY", CIUKI_R3D_QUERY, 1u},
    {"constant.CIUKI_R3D_QUERY_SYSTEM_GL", CIUKI_R3D_QUERY_SYSTEM_GL, 1u}, /* fx-d3d89 round 4 */
    {"constant.CIUKI_R3D_OPEN", CIUKI_R3D_OPEN, 2u},
    {"constant.CIUKI_R3D_CLOSE", CIUKI_R3D_CLOSE, 3u},
    {"constant.CIUKI_R3D_RESOURCE", CIUKI_R3D_RESOURCE, 4u},
    {"constant.CIUKI_R3D_FREE", CIUKI_R3D_FREE, 5u},
    {"constant.CIUKI_R3D_UPLOAD", CIUKI_R3D_UPLOAD, 6u},
    {"constant.CIUKI_R3D_READ", CIUKI_R3D_READ, 7u},
    {"constant.CIUKI_R3D_TEXTURE", CIUKI_R3D_TEXTURE, 8u},
    {"constant.CIUKI_R3D_SUBMIT", CIUKI_R3D_SUBMIT, 9u},
    {"constant.CIUKI_R3D_WAIT", CIUKI_R3D_WAIT, 10u},
    {"constant.CIUKI_R3D_PRESENT", CIUKI_R3D_PRESENT, 11u},
    {"constant.CIUKI_R3D_DRM", CIUKI_R3D_DRM, 12u},
    {"constant.CIUKI_R3D_PRESENT_WINDOW", CIUKI_R3D_PRESENT_WINDOW, 13u},
    {"constant.CIUKI_DRM_VERSION", CIUKI_DRM_VERSION, 1u},
    {"constant.CIUKI_DRM_QUERY", CIUKI_DRM_QUERY, 1u},
    {"constant.CIUKI_DRM_OPEN", CIUKI_DRM_OPEN, 2u},
    {"constant.CIUKI_DRM_CLOSE", CIUKI_DRM_CLOSE, 3u},
    {"constant.CIUKI_DRM_CONTROL", CIUKI_DRM_CONTROL, 4u},
    {"constant.CIUKI_DRM_UPLOAD", CIUKI_DRM_UPLOAD, 5u},
    {"constant.CIUKI_DRM_READ", CIUKI_DRM_READ, 6u},
    {"constant.CIUKI_DRM_PRESENT", CIUKI_DRM_PRESENT, 7u},
    {"constant.CIUKI_DRM_PRESENT_PLANE", CIUKI_DRM_PRESENT_PLANE, 8u},
    {"constant.CIUKI_DRM_PRESENT_WINDOW", CIUKI_DRM_PRESENT_WINDOW, 9u},
    {"constant.CIUKI_DRM_CONTROL_REF", CIUKI_DRM_CONTROL_REF, 10u},
    {"constant.CIUKI_DRM_PRESENT_BOXES", CIUKI_DRM_PRESENT_BOXES, 11u},
    {"constant.CIUKI_DRM_DESKTOP_TOKEN", CIUKI_DRM_DESKTOP_TOKEN, 0xDE5C3D01u},
    {"constant.CIUKI_DRM_PRESENT_ASYNC", CIUKI_DRM_PRESENT_ASYNC, 1u},
    {"constant.CIUKI_DRM_TEXTURE", CIUKI_DRM_TEXTURE, 1u},
    {"constant.CIUKI_DRM_FRONT", CIUKI_DRM_FRONT, 2u},
    {"constant.CIUKI_DRM_BACK", CIUKI_DRM_BACK, 3u},
    {"constant.CIUKI_DRM_DEPTH", CIUKI_DRM_DEPTH, 4u},
    {"constant.CIUKI_DRM_AGP_TEXTURE", CIUKI_DRM_AGP_TEXTURE, 5u},
    {"sizeof.ciuki_drm_info", (uint32_t)sizeof(struct ciuki_drm_info), 84u},
    {"alignof.ciuki_drm_info", (uint32_t)_Alignof(struct ciuki_drm_info), 4u},
    {"offsetof.ciuki_drm_info.version", (uint32_t)__builtin_offsetof(struct ciuki_drm_info, version), 0u},
    {"offsetof.ciuki_drm_info.driver", (uint32_t)__builtin_offsetof(struct ciuki_drm_info, driver), 4u},
    {"offsetof.ciuki_drm_info.chipset", (uint32_t)__builtin_offsetof(struct ciuki_drm_info, chipset), 8u},
    {"offsetof.ciuki_drm_info.generation", (uint32_t)__builtin_offsetof(struct ciuki_drm_info, generation), 12u},
    {"offsetof.ciuki_drm_info.width", (uint32_t)__builtin_offsetof(struct ciuki_drm_info, width), 16u},
    {"offsetof.ciuki_drm_info.height", (uint32_t)__builtin_offsetof(struct ciuki_drm_info, height), 20u},
    {"offsetof.ciuki_drm_info.color_bits", (uint32_t)__builtin_offsetof(struct ciuki_drm_info, color_bits), 24u},
    {"offsetof.ciuki_drm_info.depth_bits", (uint32_t)__builtin_offsetof(struct ciuki_drm_info, depth_bits), 28u},
    {"offsetof.ciuki_drm_info.heap_first", (uint32_t)__builtin_offsetof(struct ciuki_drm_info, heap_first), 32u},
    {"offsetof.ciuki_drm_info.heap_bytes", (uint32_t)__builtin_offsetof(struct ciuki_drm_info, heap_bytes), 36u},
    {"offsetof.ciuki_drm_info.front", (uint32_t)__builtin_offsetof(struct ciuki_drm_info, front), 40u},
    {"offsetof.ciuki_drm_info.back", (uint32_t)__builtin_offsetof(struct ciuki_drm_info, back), 44u},
    {"offsetof.ciuki_drm_info.depth", (uint32_t)__builtin_offsetof(struct ciuki_drm_info, depth), 48u},
    {"offsetof.ciuki_drm_info.color_pitch", (uint32_t)__builtin_offsetof(struct ciuki_drm_info, color_pitch), 52u},
    {"offsetof.ciuki_drm_info.depth_pitch", (uint32_t)__builtin_offsetof(struct ciuki_drm_info, depth_pitch), 56u},
    {"offsetof.ciuki_drm_info.texture", (uint32_t)__builtin_offsetof(struct ciuki_drm_info, texture), 60u},
    {"offsetof.ciuki_drm_info.texture_bytes", (uint32_t)__builtin_offsetof(struct ciuki_drm_info, texture_bytes), 64u},
    {"offsetof.ciuki_drm_info.aperture_pitch", (uint32_t)__builtin_offsetof(struct ciuki_drm_info, aperture_pitch), 68u},
    {"offsetof.ciuki_drm_info.agp_texture", (uint32_t)__builtin_offsetof(struct ciuki_drm_info, agp_texture), 72u},
    {"offsetof.ciuki_drm_info.agp_texture_bytes", (uint32_t)__builtin_offsetof(struct ciuki_drm_info, agp_texture_bytes), 76u},
    {"offsetof.ciuki_drm_info.flags", (uint32_t)__builtin_offsetof(struct ciuki_drm_info, flags), 80u},
    {"constant.CIUKI_DRM_INFO_V1_BYTES", CIUKI_DRM_INFO_V1_BYTES, 80u},
    {"constant.CIUKI_DRM_INFO_PAGE_FLIP", CIUKI_DRM_INFO_PAGE_FLIP, 1u},
    {"constant.CIUKI_DRM_INFO_PRESENT_PLANE", CIUKI_DRM_INFO_PRESENT_PLANE, 2u}, /* fx-d3d89 round 3 */
    {"sizeof.ciuki_drm_cmdbuf", (uint32_t)sizeof(struct ciuki_drm_cmdbuf), 16u},
    {"alignof.ciuki_drm_cmdbuf", (uint32_t)_Alignof(struct ciuki_drm_cmdbuf), 4u},
    {"offsetof.ciuki_drm_cmdbuf.command_bytes", (uint32_t)__builtin_offsetof(struct ciuki_drm_cmdbuf, command_bytes), 0u},
    {"offsetof.ciuki_drm_cmdbuf.vertex_bytes", (uint32_t)__builtin_offsetof(struct ciuki_drm_cmdbuf, vertex_bytes), 4u},
    {"offsetof.ciuki_drm_cmdbuf.vertex_stride", (uint32_t)__builtin_offsetof(struct ciuki_drm_cmdbuf, vertex_stride), 8u},
    {"offsetof.ciuki_drm_cmdbuf.box_count", (uint32_t)__builtin_offsetof(struct ciuki_drm_cmdbuf, box_count), 12u},
    {"sizeof.ciuki_drm_cmdbuf_ref", (uint32_t)sizeof(struct ciuki_drm_cmdbuf_ref), 28u},
    {"alignof.ciuki_drm_cmdbuf_ref", (uint32_t)_Alignof(struct ciuki_drm_cmdbuf_ref), 4u},
    {"offsetof.ciuki_drm_cmdbuf_ref.command_address", (uint32_t)__builtin_offsetof(struct ciuki_drm_cmdbuf_ref, command_address), 0u},
    {"offsetof.ciuki_drm_cmdbuf_ref.command_bytes", (uint32_t)__builtin_offsetof(struct ciuki_drm_cmdbuf_ref, command_bytes), 4u},
    {"offsetof.ciuki_drm_cmdbuf_ref.vertex_address", (uint32_t)__builtin_offsetof(struct ciuki_drm_cmdbuf_ref, vertex_address), 8u},
    {"offsetof.ciuki_drm_cmdbuf_ref.vertex_bytes", (uint32_t)__builtin_offsetof(struct ciuki_drm_cmdbuf_ref, vertex_bytes), 12u},
    {"offsetof.ciuki_drm_cmdbuf_ref.vertex_stride", (uint32_t)__builtin_offsetof(struct ciuki_drm_cmdbuf_ref, vertex_stride), 16u},
    {"offsetof.ciuki_drm_cmdbuf_ref.box_address", (uint32_t)__builtin_offsetof(struct ciuki_drm_cmdbuf_ref, box_address), 20u},
    {"offsetof.ciuki_drm_cmdbuf_ref.box_count", (uint32_t)__builtin_offsetof(struct ciuki_drm_cmdbuf_ref, box_count), 24u},
    {"sizeof.ciuki_drm_ioctl_ref", (uint32_t)sizeof(struct ciuki_drm_ioctl_ref), 16u},
    {"alignof.ciuki_drm_ioctl_ref", (uint32_t)_Alignof(struct ciuki_drm_ioctl_ref), 4u},
    {"offsetof.ciuki_drm_ioctl_ref.argument_address", (uint32_t)__builtin_offsetof(struct ciuki_drm_ioctl_ref, argument_address), 0u},
    {"offsetof.ciuki_drm_ioctl_ref.argument_bytes", (uint32_t)__builtin_offsetof(struct ciuki_drm_ioctl_ref, argument_bytes), 4u},
    {"offsetof.ciuki_drm_ioctl_ref.data_address", (uint32_t)__builtin_offsetof(struct ciuki_drm_ioctl_ref, data_address), 8u},
    {"offsetof.ciuki_drm_ioctl_ref.data_bytes", (uint32_t)__builtin_offsetof(struct ciuki_drm_ioctl_ref, data_bytes), 12u},
    {"constant.CIUKI_DRM_IOCTL_ARGUMENT_MAX", CIUKI_DRM_IOCTL_ARGUMENT_MAX, 4096u},
    {"sizeof.ciuki_drm_map", (uint32_t)sizeof(struct ciuki_drm_map), 32u},
    {"alignof.ciuki_drm_map", (uint32_t)_Alignof(struct ciuki_drm_map), 4u},
    {"offsetof.ciuki_drm_map.offset", (uint32_t)__builtin_offsetof(struct ciuki_drm_map, offset), 0u},
    {"offsetof.ciuki_drm_map.bytes", (uint32_t)__builtin_offsetof(struct ciuki_drm_map, bytes), 8u},
    {"offsetof.ciuki_drm_map.prot", (uint32_t)__builtin_offsetof(struct ciuki_drm_map, prot), 16u},
    {"offsetof.ciuki_drm_map.pad", (uint32_t)__builtin_offsetof(struct ciuki_drm_map, pad), 20u},
    {"offsetof.ciuki_drm_map.address", (uint32_t)__builtin_offsetof(struct ciuki_drm_map, address), 24u},
    {"sizeof.ciuki_drm_unmap", (uint32_t)sizeof(struct ciuki_drm_unmap), 16u},
    {"alignof.ciuki_drm_unmap", (uint32_t)_Alignof(struct ciuki_drm_unmap), 4u},
    {"offsetof.ciuki_drm_unmap.address", (uint32_t)__builtin_offsetof(struct ciuki_drm_unmap, address), 0u},
    {"offsetof.ciuki_drm_unmap.bytes", (uint32_t)__builtin_offsetof(struct ciuki_drm_unmap, bytes), 8u},
    {"constant.CIUKI_DRM_IOCTL_TYPE", CIUKI_DRM_IOCTL_TYPE, 0x43u},
    {"constant.CIUKI_DRM_IOCTL_MAP", CIUKI_DRM_IOCTL_MAP, 0xC0204301u},
    {"constant.CIUKI_DRM_IOCTL_UNMAP", CIUKI_DRM_IOCTL_UNMAP, 0x40104302u},
    /* fx-svga round 4: the private PRESENT request, _IOW('C', 3, 24 bytes). */
    {"sizeof.ciuki_drm_present", (uint32_t)sizeof(struct ciuki_drm_present), 24u},
    {"alignof.ciuki_drm_present", (uint32_t)_Alignof(struct ciuki_drm_present), 4u},
    {"offsetof.ciuki_drm_present.handle", (uint32_t)__builtin_offsetof(struct ciuki_drm_present, handle), 0u},
    {"offsetof.ciuki_drm_present.offset", (uint32_t)__builtin_offsetof(struct ciuki_drm_present, offset), 4u},
    {"offsetof.ciuki_drm_present.pitch", (uint32_t)__builtin_offsetof(struct ciuki_drm_present, pitch), 8u},
    {"offsetof.ciuki_drm_present.width", (uint32_t)__builtin_offsetof(struct ciuki_drm_present, width), 12u},
    {"offsetof.ciuki_drm_present.height", (uint32_t)__builtin_offsetof(struct ciuki_drm_present, height), 16u},
    {"offsetof.ciuki_drm_present.cpp", (uint32_t)__builtin_offsetof(struct ciuki_drm_present, cpp), 20u},
    {"constant.CIUKI_DRM_IOCTL_PRESENT", CIUKI_DRM_IOCTL_PRESENT, 0x40184303u},
    /* fx-chromefin copied application XvMC ABI. */
    {"sizeof.ciuki_drm_xvmc", (uint32_t)sizeof(struct ciuki_drm_xvmc), 88u},
    {"alignof.ciuki_drm_xvmc", (uint32_t)_Alignof(struct ciuki_drm_xvmc), 4u},
    {"offsetof.ciuki_drm_xvmc.version", (uint32_t)__builtin_offsetof(struct ciuki_drm_xvmc, version), 0u},
    {"offsetof.ciuki_drm_xvmc.operation", (uint32_t)__builtin_offsetof(struct ciuki_drm_xvmc, operation), 4u},
    {"offsetof.ciuki_drm_xvmc.object", (uint32_t)__builtin_offsetof(struct ciuki_drm_xvmc, object), 8u},
    {"offsetof.ciuki_drm_xvmc.context", (uint32_t)__builtin_offsetof(struct ciuki_drm_xvmc, context), 12u},
    {"offsetof.ciuki_drm_xvmc.past", (uint32_t)__builtin_offsetof(struct ciuki_drm_xvmc, past), 16u},
    {"offsetof.ciuki_drm_xvmc.future", (uint32_t)__builtin_offsetof(struct ciuki_drm_xvmc, future), 20u},
    {"offsetof.ciuki_drm_xvmc.format", (uint32_t)__builtin_offsetof(struct ciuki_drm_xvmc, format), 24u},
    {"offsetof.ciuki_drm_xvmc.width", (uint32_t)__builtin_offsetof(struct ciuki_drm_xvmc, width), 28u},
    {"offsetof.ciuki_drm_xvmc.height", (uint32_t)__builtin_offsetof(struct ciuki_drm_xvmc, height), 32u},
    {"offsetof.ciuki_drm_xvmc.flags", (uint32_t)__builtin_offsetof(struct ciuki_drm_xvmc, flags), 36u},
    {"offsetof.ciuki_drm_xvmc.src_x", (uint32_t)__builtin_offsetof(struct ciuki_drm_xvmc, src_x), 40u},
    {"offsetof.ciuki_drm_xvmc.src_y", (uint32_t)__builtin_offsetof(struct ciuki_drm_xvmc, src_y), 44u},
    {"offsetof.ciuki_drm_xvmc.src_width", (uint32_t)__builtin_offsetof(struct ciuki_drm_xvmc, src_width), 48u},
    {"offsetof.ciuki_drm_xvmc.src_height", (uint32_t)__builtin_offsetof(struct ciuki_drm_xvmc, src_height), 52u},
    {"offsetof.ciuki_drm_xvmc.dst_x", (uint32_t)__builtin_offsetof(struct ciuki_drm_xvmc, dst_x), 56u},
    {"offsetof.ciuki_drm_xvmc.dst_y", (uint32_t)__builtin_offsetof(struct ciuki_drm_xvmc, dst_y), 60u},
    {"offsetof.ciuki_drm_xvmc.dst_width", (uint32_t)__builtin_offsetof(struct ciuki_drm_xvmc, dst_width), 64u},
    {"offsetof.ciuki_drm_xvmc.dst_height", (uint32_t)__builtin_offsetof(struct ciuki_drm_xvmc, dst_height), 68u},
    {"offsetof.ciuki_drm_xvmc.bytes", (uint32_t)__builtin_offsetof(struct ciuki_drm_xvmc, bytes), 72u},
    {"offsetof.ciuki_drm_xvmc.count", (uint32_t)__builtin_offsetof(struct ciuki_drm_xvmc, count), 76u},
    {"offsetof.ciuki_drm_xvmc.result", (uint32_t)__builtin_offsetof(struct ciuki_drm_xvmc, result), 80u},
    {"offsetof.ciuki_drm_xvmc.reserved", (uint32_t)__builtin_offsetof(struct ciuki_drm_xvmc, reserved), 84u},
    {"sizeof.ciuki_xvmc_mpeg", (uint32_t)sizeof(struct ciuki_xvmc_mpeg), 36u},
    {"alignof.ciuki_xvmc_mpeg", (uint32_t)_Alignof(struct ciuki_xvmc_mpeg), 4u},
    {"offsetof.ciuki_xvmc_mpeg.backward_vertical", (uint32_t)__builtin_offsetof(struct ciuki_xvmc_mpeg, backward_vertical), 0u},
    {"offsetof.ciuki_xvmc_mpeg.backward_horizontal", (uint32_t)__builtin_offsetof(struct ciuki_xvmc_mpeg, backward_horizontal), 4u},
    {"offsetof.ciuki_xvmc_mpeg.forward_vertical", (uint32_t)__builtin_offsetof(struct ciuki_xvmc_mpeg, forward_vertical), 8u},
    {"offsetof.ciuki_xvmc_mpeg.forward_horizontal", (uint32_t)__builtin_offsetof(struct ciuki_xvmc_mpeg, forward_horizontal), 12u},
    {"offsetof.ciuki_xvmc_mpeg.picture_structure", (uint32_t)__builtin_offsetof(struct ciuki_xvmc_mpeg, picture_structure), 16u},
    {"offsetof.ciuki_xvmc_mpeg.intra_dc_precision", (uint32_t)__builtin_offsetof(struct ciuki_xvmc_mpeg, intra_dc_precision), 20u},
    {"offsetof.ciuki_xvmc_mpeg.picture_coding_type", (uint32_t)__builtin_offsetof(struct ciuki_xvmc_mpeg, picture_coding_type), 24u},
    {"offsetof.ciuki_xvmc_mpeg.mpeg_coding", (uint32_t)__builtin_offsetof(struct ciuki_xvmc_mpeg, mpeg_coding), 28u},
    {"offsetof.ciuki_xvmc_mpeg.flags", (uint32_t)__builtin_offsetof(struct ciuki_xvmc_mpeg, flags), 32u},
    {"sizeof.ciuki_xvmc_matrix", (uint32_t)sizeof(struct ciuki_xvmc_matrix), 272u},
    {"alignof.ciuki_xvmc_matrix", (uint32_t)_Alignof(struct ciuki_xvmc_matrix), 4u},
    {"offsetof.ciuki_xvmc_matrix.load_intra", (uint32_t)__builtin_offsetof(struct ciuki_xvmc_matrix, load_intra), 0u},
    {"offsetof.ciuki_xvmc_matrix.load_non_intra", (uint32_t)__builtin_offsetof(struct ciuki_xvmc_matrix, load_non_intra), 4u},
    {"offsetof.ciuki_xvmc_matrix.load_chroma_intra", (uint32_t)__builtin_offsetof(struct ciuki_xvmc_matrix, load_chroma_intra), 8u},
    {"offsetof.ciuki_xvmc_matrix.load_chroma_non_intra", (uint32_t)__builtin_offsetof(struct ciuki_xvmc_matrix, load_chroma_non_intra), 12u},
    {"offsetof.ciuki_xvmc_matrix.intra", (uint32_t)__builtin_offsetof(struct ciuki_xvmc_matrix, intra), 16u},
    {"offsetof.ciuki_xvmc_matrix.non_intra", (uint32_t)__builtin_offsetof(struct ciuki_xvmc_matrix, non_intra), 80u},
    {"offsetof.ciuki_xvmc_matrix.chroma_intra", (uint32_t)__builtin_offsetof(struct ciuki_xvmc_matrix, chroma_intra), 144u},
    {"offsetof.ciuki_xvmc_matrix.chroma_non_intra", (uint32_t)__builtin_offsetof(struct ciuki_xvmc_matrix, chroma_non_intra), 208u},
    {"sizeof.ciuki_xvmc_slice", (uint32_t)sizeof(struct ciuki_xvmc_slice), 12u},
    {"alignof.ciuki_xvmc_slice", (uint32_t)_Alignof(struct ciuki_xvmc_slice), 4u},
    {"offsetof.ciuki_xvmc_slice.offset", (uint32_t)__builtin_offsetof(struct ciuki_xvmc_slice, offset), 0u},
    {"offsetof.ciuki_xvmc_slice.bytes", (uint32_t)__builtin_offsetof(struct ciuki_xvmc_slice, bytes), 4u},
    {"offsetof.ciuki_xvmc_slice.code", (uint32_t)__builtin_offsetof(struct ciuki_xvmc_slice, code), 8u},
    {"sizeof.ciuki_xvmc_attribute", (uint32_t)sizeof(struct ciuki_xvmc_attribute), 80u},
    {"alignof.ciuki_xvmc_attribute", (uint32_t)_Alignof(struct ciuki_xvmc_attribute), 4u},
    {"offsetof.ciuki_xvmc_attribute.atom", (uint32_t)__builtin_offsetof(struct ciuki_xvmc_attribute, atom), 0u},
    {"offsetof.ciuki_xvmc_attribute.flags", (uint32_t)__builtin_offsetof(struct ciuki_xvmc_attribute, flags), 4u},
    {"offsetof.ciuki_xvmc_attribute.minimum", (uint32_t)__builtin_offsetof(struct ciuki_xvmc_attribute, minimum), 8u},
    {"offsetof.ciuki_xvmc_attribute.maximum", (uint32_t)__builtin_offsetof(struct ciuki_xvmc_attribute, maximum), 12u},
    {"offsetof.ciuki_xvmc_attribute.name", (uint32_t)__builtin_offsetof(struct ciuki_xvmc_attribute, name), 16u},
    {"constant.CIUKI_DRM_IOCTL_XVMC", CIUKI_DRM_IOCTL_XVMC, 0xC0584304u},
    {"constant.CIUKI_XVMC_VERSION", CIUKI_XVMC_VERSION, 1u},
    {"constant.CIUKI_XVMC_CREATE_CONTEXT", CIUKI_XVMC_CREATE_CONTEXT, 1u},
    {"constant.CIUKI_XVMC_DESTROY_CONTEXT", CIUKI_XVMC_DESTROY_CONTEXT, 2u},
    {"constant.CIUKI_XVMC_CREATE_SURFACE", CIUKI_XVMC_CREATE_SURFACE, 3u},
    {"constant.CIUKI_XVMC_DESTROY_SURFACE", CIUKI_XVMC_DESTROY_SURFACE, 4u},
    {"constant.CIUKI_XVMC_CREATE_SUBPICTURE", CIUKI_XVMC_CREATE_SUBPICTURE, 5u},
    {"constant.CIUKI_XVMC_DESTROY_SUBPICTURE", CIUKI_XVMC_DESTROY_SUBPICTURE, 6u},
    {"constant.CIUKI_XVMC_DECODE", CIUKI_XVMC_DECODE, 7u},
    {"constant.CIUKI_XVMC_MATRIX", CIUKI_XVMC_MATRIX, 8u},
    {"constant.CIUKI_XVMC_CLEAR", CIUKI_XVMC_CLEAR, 9u},
    {"constant.CIUKI_XVMC_COMPOSITE", CIUKI_XVMC_COMPOSITE, 10u},
    {"constant.CIUKI_XVMC_PALETTE", CIUKI_XVMC_PALETTE, 11u},
    {"constant.CIUKI_XVMC_BLEND", CIUKI_XVMC_BLEND, 12u},
    {"constant.CIUKI_XVMC_PRESENT", CIUKI_XVMC_PRESENT, 13u},
    {"constant.CIUKI_XVMC_HIDE", CIUKI_XVMC_HIDE, 14u},
    {"constant.CIUKI_XVMC_STATUS", CIUKI_XVMC_STATUS, 15u},
    {"constant.CIUKI_XVMC_ATTRIBUTES", CIUKI_XVMC_ATTRIBUTES, 16u},
    {"constant.CIUKI_XVMC_SET_ATTRIBUTE", CIUKI_XVMC_SET_ATTRIBUTE, 17u},
    {"constant.CIUKI_XVMC_GET_ATTRIBUTE", CIUKI_XVMC_GET_ATTRIBUTE, 18u},
    {"constant.CIUKI_XVMC_COPY", CIUKI_XVMC_COPY, 19u},
    {"constant.CIUKI_XVMC_QUERY_VERSION", CIUKI_XVMC_QUERY_VERSION, 20u},
    {"constant.CIUKI_XVMC_LIST_SURFACES", CIUKI_XVMC_LIST_SURFACES, 21u},
    {"constant.CIUKI_XVMC_LIST_SUBPICTURES", CIUKI_XVMC_LIST_SUBPICTURES, 22u},
    {"constant.CIUKI_DRM_WAIT_VBLANK", CIUKI_DRM_WAIT_VBLANK, 12u},
    {"sizeof.ciuki_drm_wait_vblank", (uint32_t)sizeof(struct ciuki_drm_wait_vblank), 16u},
    {"alignof.ciuki_drm_wait_vblank", (uint32_t)_Alignof(struct ciuki_drm_wait_vblank), 4u},
    {"offsetof.ciuki_drm_wait_vblank.type", (uint32_t)__builtin_offsetof(struct ciuki_drm_wait_vblank, type), 0u},
    {"offsetof.ciuki_drm_wait_vblank.sequence", (uint32_t)__builtin_offsetof(struct ciuki_drm_wait_vblank, sequence), 4u},
    {"offsetof.ciuki_drm_wait_vblank.tval_sec", (uint32_t)__builtin_offsetof(struct ciuki_drm_wait_vblank, tval_sec), 8u},
    {"offsetof.ciuki_drm_wait_vblank.tval_usec", (uint32_t)__builtin_offsetof(struct ciuki_drm_wait_vblank, tval_usec), 12u},
    {"constant.CIUKI_DRM_AGES", CIUKI_DRM_AGES, 13u},
    {"constant.CIUKI_DRM_AGES_MAX", CIUKI_DRM_AGES_MAX, 7u},
    {"sizeof.ciuki_drm_ages", (uint32_t)sizeof(struct ciuki_drm_ages), 32u},
    {"alignof.ciuki_drm_ages", (uint32_t)_Alignof(struct ciuki_drm_ages), 4u},
    {"constant.CIUKI_DRM_BUFFERS", CIUKI_DRM_BUFFERS, 14u},   /* fx-r300 c24 */
    {"offsetof.ciuki_drm_ages.count", (uint32_t)__builtin_offsetof(struct ciuki_drm_ages, count), 0u},
    {"offsetof.ciuki_drm_ages.age", (uint32_t)__builtin_offsetof(struct ciuki_drm_ages, age), 4u},
    {"constant.CIUKI_DRM_VOODOO_TOKEN", CIUKI_DRM_VOODOO_TOKEN, 0x3DF00012u},
    {"constant.CIUKI_DRM_RENDER_TOKEN", CIUKI_DRM_RENDER_TOKEN, 0x3D4E0D01u},   /* fx-drmrender */
    {"constant.CIUKI_DRM_RENDER_CLIENTS", CIUKI_DRM_RENDER_CLIENTS, 8u},       /* fx-drmrender */
    {"constant.CIUKI_R3D_D16", CIUKI_R3D_D16, 1u},
    {"constant.CIUKI_R3D_ARGB8888", CIUKI_R3D_ARGB8888, 1u},
    {"constant.CIUKI_R3D_RGB565", CIUKI_R3D_RGB565, 4u},
    {"constant.CIUKI_R3D_ARGB4444", CIUKI_R3D_ARGB4444, 8u},
    {"constant.CIUKI_R3D_WIRE_LIMIT", CIUKI_R3D_WIRE_LIMIT, 6291456u},
    {"sizeof.ciuki_r3d_sampler", (uint32_t)sizeof(struct ciuki_r3d_sampler), 16u},
    {"alignof.ciuki_r3d_sampler", (uint32_t)_Alignof(struct ciuki_r3d_sampler), 4u},
    {"offsetof.ciuki_r3d_sampler.combine", (uint32_t)__builtin_offsetof(struct ciuki_r3d_sampler, combine), 0u},
    {"offsetof.ciuki_r3d_sampler.filter", (uint32_t)__builtin_offsetof(struct ciuki_r3d_sampler, filter), 4u},
    {"offsetof.ciuki_r3d_sampler.repeat_u", (uint32_t)__builtin_offsetof(struct ciuki_r3d_sampler, repeat_u), 8u},
    {"offsetof.ciuki_r3d_sampler.repeat_v", (uint32_t)__builtin_offsetof(struct ciuki_r3d_sampler, repeat_v), 12u},
    {"sizeof.ciuki_r3d_state", (uint32_t)sizeof(struct ciuki_r3d_state), 64u},
    {"alignof.ciuki_r3d_state", (uint32_t)_Alignof(struct ciuki_r3d_state), 4u},
    {"offsetof.ciuki_r3d_state.depth_func", (uint32_t)__builtin_offsetof(struct ciuki_r3d_state, depth_func), 0u},
    {"offsetof.ciuki_r3d_state.alpha_func", (uint32_t)__builtin_offsetof(struct ciuki_r3d_state, alpha_func), 4u},
    {"offsetof.ciuki_r3d_state.alpha_ref", (uint32_t)__builtin_offsetof(struct ciuki_r3d_state, alpha_ref), 8u},
    {"offsetof.ciuki_r3d_state.alpha_test", (uint32_t)__builtin_offsetof(struct ciuki_r3d_state, alpha_test), 12u},
    {"offsetof.ciuki_r3d_state.blend", (uint32_t)__builtin_offsetof(struct ciuki_r3d_state, blend), 16u},
    {"offsetof.ciuki_r3d_state.source", (uint32_t)__builtin_offsetof(struct ciuki_r3d_state, source), 20u},
    {"offsetof.ciuki_r3d_state.destination", (uint32_t)__builtin_offsetof(struct ciuki_r3d_state, destination), 24u},
    {"offsetof.ciuki_r3d_state.flat", (uint32_t)__builtin_offsetof(struct ciuki_r3d_state, flat), 28u},
    {"offsetof.ciuki_r3d_state.sampler", (uint32_t)__builtin_offsetof(struct ciuki_r3d_state, sampler), 32u},
    {"sizeof.ciuki_r3d_vertex", (uint32_t)sizeof(struct ciuki_r3d_vertex), 28u},
    {"alignof.ciuki_r3d_vertex", (uint32_t)_Alignof(struct ciuki_r3d_vertex), 4u},
    {"offsetof.ciuki_r3d_vertex.x", (uint32_t)__builtin_offsetof(struct ciuki_r3d_vertex, x), 0u},
    {"offsetof.ciuki_r3d_vertex.y", (uint32_t)__builtin_offsetof(struct ciuki_r3d_vertex, y), 4u},
    {"offsetof.ciuki_r3d_vertex.z", (uint32_t)__builtin_offsetof(struct ciuki_r3d_vertex, z), 8u},
    {"offsetof.ciuki_r3d_vertex.rhw", (uint32_t)__builtin_offsetof(struct ciuki_r3d_vertex, rhw), 12u},
    {"offsetof.ciuki_r3d_vertex.color", (uint32_t)__builtin_offsetof(struct ciuki_r3d_vertex, color), 16u},
    {"offsetof.ciuki_r3d_vertex.u", (uint32_t)__builtin_offsetof(struct ciuki_r3d_vertex, u), 20u},
    {"offsetof.ciuki_r3d_vertex.v", (uint32_t)__builtin_offsetof(struct ciuki_r3d_vertex, v), 24u},
    {"sizeof.ciuki_r3d_draw", (uint32_t)sizeof(struct ciuki_r3d_draw), 28820u},
    {"alignof.ciuki_r3d_draw", (uint32_t)_Alignof(struct ciuki_r3d_draw), 4u},
    {"offsetof.ciuki_r3d_draw.flags", (uint32_t)__builtin_offsetof(struct ciuki_r3d_draw, flags), 0u},
    {"offsetof.ciuki_r3d_draw.target", (uint32_t)__builtin_offsetof(struct ciuki_r3d_draw, target), 4u},
    {"offsetof.ciuki_r3d_draw.depth", (uint32_t)__builtin_offsetof(struct ciuki_r3d_draw, depth), 8u},
    {"offsetof.ciuki_r3d_draw.texture", (uint32_t)__builtin_offsetof(struct ciuki_r3d_draw, texture), 12u},
    {"offsetof.ciuki_r3d_draw.copy_target", (uint32_t)__builtin_offsetof(struct ciuki_r3d_draw, copy_target), 16u},
    {"offsetof.ciuki_r3d_draw.clear_color", (uint32_t)__builtin_offsetof(struct ciuki_r3d_draw, clear_color), 20u},
    {"offsetof.ciuki_r3d_draw.clear_depth", (uint32_t)__builtin_offsetof(struct ciuki_r3d_draw, clear_depth), 24u},
    {"offsetof.ciuki_r3d_draw.count", (uint32_t)__builtin_offsetof(struct ciuki_r3d_draw, count), 28u},
    {"offsetof.ciuki_r3d_draw.texture1", (uint32_t)__builtin_offsetof(struct ciuki_r3d_draw, texture1), 32u},
    {"offsetof.ciuki_r3d_draw.state", (uint32_t)__builtin_offsetof(struct ciuki_r3d_draw, state), 36u},
    {"offsetof.ciuki_r3d_draw.flat_color", (uint32_t)__builtin_offsetof(struct ciuki_r3d_draw, flat_color), 100u},
    {"offsetof.ciuki_r3d_draw.uv1", (uint32_t)__builtin_offsetof(struct ciuki_r3d_draw, uv1), 1124u},
    {"rows.ciuki_r3d_draw.uv1", sizeof(((struct ciuki_r3d_draw *)0)->uv1) / sizeof(((struct ciuki_r3d_draw *)0)->uv1[0]), 768u},
    {"components.ciuki_r3d_draw.uv1", sizeof(((struct ciuki_r3d_draw *)0)->uv1[0]) / sizeof(((struct ciuki_r3d_draw *)0)->uv1[0][0]), 2u},
    {"strideof.ciuki_r3d_draw.uv1", sizeof(((struct ciuki_r3d_draw *)0)->uv1[0]), 8u},
    {"offsetof.ciuki_r3d_draw.vertices", (uint32_t)__builtin_offsetof(struct ciuki_r3d_draw, vertices), 7268u},
    {"sizeof.ciuki_r3d_caps", (uint32_t)sizeof(struct ciuki_r3d_caps), 84u},
    {"alignof.ciuki_r3d_caps", (uint32_t)_Alignof(struct ciuki_r3d_caps), 4u},
    {"offsetof.ciuki_r3d_caps.version", (uint32_t)__builtin_offsetof(struct ciuki_r3d_caps, version), 0u},
    {"offsetof.ciuki_r3d_caps.generation", (uint32_t)__builtin_offsetof(struct ciuki_r3d_caps, generation), 4u},
    {"offsetof.ciuki_r3d_caps.features", (uint32_t)__builtin_offsetof(struct ciuki_r3d_caps, features), 8u},
    {"offsetof.ciuki_r3d_caps.max_size", (uint32_t)__builtin_offsetof(struct ciuki_r3d_caps, max_size), 12u},
    {"offsetof.ciuki_r3d_caps.max_vertices", (uint32_t)__builtin_offsetof(struct ciuki_r3d_caps, max_vertices), 16u},
    {"offsetof.ciuki_r3d_caps.texture_units", (uint32_t)__builtin_offsetof(struct ciuki_r3d_caps, texture_units), 20u},
    {"offsetof.ciuki_r3d_caps.texture_bytes", (uint32_t)__builtin_offsetof(struct ciuki_r3d_caps, texture_bytes), 24u},
    {"offsetof.ciuki_r3d_caps.max_texture_size", (uint32_t)__builtin_offsetof(struct ciuki_r3d_caps, max_texture_size), 28u},
    {"offsetof.ciuki_r3d_caps.depth_formats", (uint32_t)__builtin_offsetof(struct ciuki_r3d_caps, depth_formats), 32u},
    {"offsetof.ciuki_r3d_caps.color_formats", (uint32_t)__builtin_offsetof(struct ciuki_r3d_caps, color_formats), 36u},
    {"offsetof.ciuki_r3d_caps.texture_formats", (uint32_t)__builtin_offsetof(struct ciuki_r3d_caps, texture_formats), 40u},
    {"offsetof.ciuki_r3d_caps.depth_functions", (uint32_t)__builtin_offsetof(struct ciuki_r3d_caps, depth_functions), 44u},
    {"offsetof.ciuki_r3d_caps.alpha_functions", (uint32_t)__builtin_offsetof(struct ciuki_r3d_caps, alpha_functions), 48u},
    {"offsetof.ciuki_r3d_caps.blend_factors", (uint32_t)__builtin_offsetof(struct ciuki_r3d_caps, blend_factors), 52u},
    {"offsetof.ciuki_r3d_caps.combine_modes", (uint32_t)__builtin_offsetof(struct ciuki_r3d_caps, combine_modes), 56u},
    {"offsetof.ciuki_r3d_caps.filters", (uint32_t)__builtin_offsetof(struct ciuki_r3d_caps, filters), 60u},
    {"offsetof.ciuki_r3d_caps.polygon_offset", (uint32_t)__builtin_offsetof(struct ciuki_r3d_caps, polygon_offset), 64u},
    {"offsetof.ciuki_r3d_caps.max_pixel_work", (uint32_t)__builtin_offsetof(struct ciuki_r3d_caps, max_pixel_work), 68u},
    {"constant.CIUKI_R3D_PROJECTIVE_BILINEAR", CIUKI_R3D_PROJECTIVE_BILINEAR, 1u},
    {"constant.CIUKI_R3D_AFFINE_EXACT", CIUKI_R3D_AFFINE_EXACT, 2u},
    {"constant.CIUKI_R3D_SAMPLE_DELTA_Q16", CIUKI_R3D_SAMPLE_DELTA_Q16, 4096u},
    {"constant.CIUKI_R3D_FILTER_FRACTION_BITS", CIUKI_R3D_FILTER_FRACTION_BITS, 8u},
    {"constant.CIUKI_R3D_LOD_DELTA_Q8", CIUKI_R3D_LOD_DELTA_Q8, 16u},
    {"offsetof.ciuki_r3d_caps.max_width", __builtin_offsetof(struct ciuki_r3d_caps,max_width), 72u},
    {"offsetof.ciuki_r3d_caps.max_height", __builtin_offsetof(struct ciuki_r3d_caps,max_height), 76u},
    {"offsetof.ciuki_r3d_caps.sampling_features", __builtin_offsetof(struct ciuki_r3d_caps,sampling_features), 80u},
    {"sizeof.ciuki_w32_render3d_args", (uint32_t)sizeof(struct ciuki_w32_render3d_args), 96u},
    {"alignof.ciuki_w32_render3d_args", (uint32_t)_Alignof(struct ciuki_w32_render3d_args), 4u},
    {"offsetof.ciuki_w32_render3d_args.header", (uint32_t)__builtin_offsetof(struct ciuki_w32_render3d_args, header), 0u},
    {"offsetof.ciuki_w32_render3d_args.action", (uint32_t)__builtin_offsetof(struct ciuki_w32_render3d_args, action), 16u},
    {"offsetof.ciuki_w32_render3d_args.context", (uint32_t)__builtin_offsetof(struct ciuki_w32_render3d_args, context), 20u},
    {"offsetof.ciuki_w32_render3d_args.resource", (uint32_t)__builtin_offsetof(struct ciuki_w32_render3d_args, resource), 24u},
    {"offsetof.ciuki_w32_render3d_args.kind", (uint32_t)__builtin_offsetof(struct ciuki_w32_render3d_args, kind), 28u},
    {"offsetof.ciuki_w32_render3d_args.width", (uint32_t)__builtin_offsetof(struct ciuki_w32_render3d_args, width), 32u},
    {"offsetof.ciuki_w32_render3d_args.height", (uint32_t)__builtin_offsetof(struct ciuki_w32_render3d_args, height), 36u},
    {"offsetof.ciuki_w32_render3d_args.format", (uint32_t)__builtin_offsetof(struct ciuki_w32_render3d_args, format), 40u},
    {"offsetof.ciuki_w32_render3d_args.levels", (uint32_t)__builtin_offsetof(struct ciuki_w32_render3d_args, levels), 44u},
    {"offsetof.ciuki_w32_render3d_args.address", (uint32_t)__builtin_offsetof(struct ciuki_w32_render3d_args, address), 48u},
    {"offsetof.ciuki_w32_render3d_args.bytes", (uint32_t)__builtin_offsetof(struct ciuki_w32_render3d_args, bytes), 52u},
    {"offsetof.ciuki_w32_render3d_args.generation", (uint32_t)__builtin_offsetof(struct ciuki_w32_render3d_args, generation), 56u},
    {"offsetof.ciuki_w32_render3d_args.sequence_lo", (uint32_t)__builtin_offsetof(struct ciuki_w32_render3d_args, sequence_lo), 60u},
    {"offsetof.ciuki_w32_render3d_args.sequence_hi", (uint32_t)__builtin_offsetof(struct ciuki_w32_render3d_args, sequence_hi), 64u},
    {"offsetof.ciuki_w32_render3d_args.ordinal_lo", (uint32_t)__builtin_offsetof(struct ciuki_w32_render3d_args, ordinal_lo), 68u},
    {"offsetof.ciuki_w32_render3d_args.ordinal_hi", (uint32_t)__builtin_offsetof(struct ciuki_w32_render3d_args, ordinal_hi), 72u},
    {"offsetof.ciuki_w32_render3d_args.timeout_ms", (uint32_t)__builtin_offsetof(struct ciuki_w32_render3d_args, timeout_ms), 76u},
    {"offsetof.ciuki_w32_render3d_args.token", (uint32_t)__builtin_offsetof(struct ciuki_w32_render3d_args, token), 80u},
    {"offsetof.ciuki_w32_render3d_args.pitch", (uint32_t)__builtin_offsetof(struct ciuki_w32_render3d_args, pitch), 84u},
    {"offsetof.ciuki_w32_render3d_args.result", (uint32_t)__builtin_offsetof(struct ciuki_w32_render3d_args, result), 88u},
    {"offsetof.ciuki_w32_render3d_args.error", (uint32_t)__builtin_offsetof(struct ciuki_w32_render3d_args, error), 92u},
    {"constant.MSG_TRUNC", MSG_TRUNC, 32u},
    {"constant.CIUKI_SOCKET_IO_V2", CIUKI_SOCKET_IO_V2, 2u},
    {"constant.SO_RX_BYTES", SO_RX_BYTES, 22u},
    {"constant.CIUKI_NET_INFO_STATS", CIUKI_NET_INFO_STATS, 2u},
    {"constant.CIUKI_RESOLVE_START", CIUKI_RESOLVE_START, 1u},
    {"constant.CIUKI_RESOLVE_POLL", CIUKI_RESOLVE_POLL, 2u},
    {"constant.CIUKI_RESOLVE_CANCEL", CIUKI_RESOLVE_CANCEL, 3u},
    {"constant.CIUKI_RESOLVE_PENDING", CIUKI_RESOLVE_PENDING, 4u},
    {"sizeof.ciuki_net_protocol_stats", sizeof(struct ciuki_net_protocol_stats), 32u},
    {"alignof.ciuki_net_protocol_stats", _Alignof(struct ciuki_net_protocol_stats), 4u},
    {"offsetof.ciuki_net_protocol_stats.received", __builtin_offsetof(struct ciuki_net_protocol_stats, received), 0u},
    {"offsetof.ciuki_net_protocol_stats.sent", __builtin_offsetof(struct ciuki_net_protocol_stats, sent), 4u},
    {"offsetof.ciuki_net_protocol_stats.dropped", __builtin_offsetof(struct ciuki_net_protocol_stats, dropped), 8u},
    {"offsetof.ciuki_net_protocol_stats.errors", __builtin_offsetof(struct ciuki_net_protocol_stats, errors), 12u},
    {"offsetof.ciuki_net_protocol_stats.checksum_errors", __builtin_offsetof(struct ciuki_net_protocol_stats, checksum_errors), 16u},
    {"offsetof.ciuki_net_protocol_stats.length_errors", __builtin_offsetof(struct ciuki_net_protocol_stats, length_errors), 20u},
    {"offsetof.ciuki_net_protocol_stats.memory_errors", __builtin_offsetof(struct ciuki_net_protocol_stats, memory_errors), 24u},
    {"offsetof.ciuki_net_protocol_stats.protocol_errors", __builtin_offsetof(struct ciuki_net_protocol_stats, protocol_errors), 28u},
    {"sizeof.ciuki_net_statistics", sizeof(struct ciuki_net_statistics), 184u},
    {"alignof.ciuki_net_statistics", _Alignof(struct ciuki_net_statistics), 4u},
    {"offsetof.ciuki_net_statistics.size", __builtin_offsetof(struct ciuki_net_statistics, size), 0u},
    {"offsetof.ciuki_net_statistics.version", __builtin_offsetof(struct ciuki_net_statistics, version), 4u},
    {"offsetof.ciuki_net_statistics.ip", __builtin_offsetof(struct ciuki_net_statistics, ip), 8u},
    {"offsetof.ciuki_net_statistics.icmp", __builtin_offsetof(struct ciuki_net_statistics, icmp), 40u},
    {"offsetof.ciuki_net_statistics.tcp", __builtin_offsetof(struct ciuki_net_statistics, tcp), 72u},
    {"offsetof.ciuki_net_statistics.udp", __builtin_offsetof(struct ciuki_net_statistics, udp), 104u},
    {"offsetof.ciuki_net_statistics.tcp_active_opens", __builtin_offsetof(struct ciuki_net_statistics, tcp_active_opens), 136u},
    {"offsetof.ciuki_net_statistics.tcp_passive_opens", __builtin_offsetof(struct ciuki_net_statistics, tcp_passive_opens), 140u},
    {"offsetof.ciuki_net_statistics.tcp_failed_connects", __builtin_offsetof(struct ciuki_net_statistics, tcp_failed_connects), 144u},
    {"offsetof.ciuki_net_statistics.tcp_resets", __builtin_offsetof(struct ciuki_net_statistics, tcp_resets), 148u},
    {"offsetof.ciuki_net_statistics.tcp_retransmitted", __builtin_offsetof(struct ciuki_net_statistics, tcp_retransmitted), 152u},
    {"offsetof.ciuki_net_statistics.tcp_received", __builtin_offsetof(struct ciuki_net_statistics, tcp_received), 156u},
    {"offsetof.ciuki_net_statistics.tcp_sent", __builtin_offsetof(struct ciuki_net_statistics, tcp_sent), 160u},
    {"offsetof.ciuki_net_statistics.tcp_receive_errors", __builtin_offsetof(struct ciuki_net_statistics, tcp_receive_errors), 164u},
    {"offsetof.ciuki_net_statistics.tcp_reset_segments", __builtin_offsetof(struct ciuki_net_statistics, tcp_reset_segments), 168u},
    {"offsetof.ciuki_net_statistics.udp_no_ports", __builtin_offsetof(struct ciuki_net_statistics, udp_no_ports), 172u},
    {"offsetof.ciuki_net_statistics.udp_receive_errors", __builtin_offsetof(struct ciuki_net_statistics, udp_receive_errors), 176u},
    {"offsetof.ciuki_net_statistics.tcp_connections", __builtin_offsetof(struct ciuki_net_statistics, tcp_connections), 180u},
    {"constant.CIUKI_NET_INFO_ROUTES", CIUKI_NET_INFO_ROUTES, 3u},
    {"constant.CIUKI_NET_ROUTES_MAX", CIUKI_NET_ROUTES_MAX, 4u},
    {"sizeof.ciuki_net_route", sizeof(struct ciuki_net_route), 16u},
    {"alignof.ciuki_net_route", _Alignof(struct ciuki_net_route), 4u},
    {"offsetof.ciuki_net_route.destination", __builtin_offsetof(struct ciuki_net_route, destination), 0u},
    {"offsetof.ciuki_net_route.mask", __builtin_offsetof(struct ciuki_net_route, mask), 4u},
    {"offsetof.ciuki_net_route.gateway", __builtin_offsetof(struct ciuki_net_route, gateway), 8u},
    {"offsetof.ciuki_net_route.interface_address", __builtin_offsetof(struct ciuki_net_route, interface_address), 12u},
    {"sizeof.ciuki_net_routes", sizeof(struct ciuki_net_routes), 80u},
    {"alignof.ciuki_net_routes", _Alignof(struct ciuki_net_routes), 4u},
    {"offsetof.ciuki_net_routes.size", __builtin_offsetof(struct ciuki_net_routes, size), 0u},
    {"offsetof.ciuki_net_routes.version", __builtin_offsetof(struct ciuki_net_routes, version), 4u},
    {"offsetof.ciuki_net_routes.count", __builtin_offsetof(struct ciuki_net_routes, count), 8u},
    {"offsetof.ciuki_net_routes.reserved", __builtin_offsetof(struct ciuki_net_routes, reserved), 12u},
    {"offsetof.ciuki_net_routes.routes", __builtin_offsetof(struct ciuki_net_routes, routes), 16u},
    {"sizeof.ciuki_resolve_query", sizeof(struct ciuki_resolve_query), 32u},
    {"alignof.ciuki_resolve_query", _Alignof(struct ciuki_resolve_query), 4u},
    {"offsetof.ciuki_resolve_query.size", __builtin_offsetof(struct ciuki_resolve_query, size), 0u},
    {"offsetof.ciuki_resolve_query.version", __builtin_offsetof(struct ciuki_resolve_query, version), 4u},
    {"offsetof.ciuki_resolve_query.action", __builtin_offsetof(struct ciuki_resolve_query, action), 8u},
    {"offsetof.ciuki_resolve_query.token", __builtin_offsetof(struct ciuki_resolve_query, token), 12u},
    {"offsetof.ciuki_resolve_query.name", __builtin_offsetof(struct ciuki_resolve_query, name), 16u},
    {"offsetof.ciuki_resolve_query.name_bytes", __builtin_offsetof(struct ciuki_resolve_query, name_bytes), 20u},
    {"offsetof.ciuki_resolve_query.address", __builtin_offsetof(struct ciuki_resolve_query, address), 24u},
    {"offsetof.ciuki_resolve_query.status", __builtin_offsetof(struct ciuki_resolve_query, status), 28u},
    /* G23: literal additive monitor/refresh contract. */
    {"constant.CIUKI_DISPLAY_MONITOR",CIUKI_DISPLAY_MONITOR,4u},
    {"constant.CIUKI_DISPLAY_REFRESH",CIUKI_DISPLAY_REFRESH,5u},
    {"constant.CIUKI_DISPLAY_SET_REFRESH",CIUKI_DISPLAY_SET_REFRESH,6u},
    {"constant.DISPLAY_GET_MONITOR",DISPLAY_GET_MONITOR,1398013957u},
    {"constant.DISPLAY_GET_REFRESH",DISPLAY_GET_REFRESH,1398013958u},
    {"constant.DISPLAY_GET_CAPTURE",DISPLAY_GET_CAPTURE,1398013959u},
    {"constant.CIUKI_DISPLAY_CAPTURE_VERSION",CIUKI_DISPLAY_CAPTURE_VERSION,1u},
    {"constant.CIUKI_DISPLAY_CAPTURE_XRGB8888",CIUKI_DISPLAY_CAPTURE_XRGB8888,1u},
    {"constant.CIUKI_DISPLAY_CAPTURE_ASLEEP",CIUKI_DISPLAY_CAPTURE_ASLEEP,6u},
    {"sizeof.ciuki_display_capture",sizeof(struct ciuki_display_capture),48u},
    {"alignof.ciuki_display_capture",_Alignof(struct ciuki_display_capture),4u},
    {"offsetof.ciuki_display_capture.version",__builtin_offsetof(struct ciuki_display_capture,version),0u},
    {"offsetof.ciuki_display_capture.size",__builtin_offsetof(struct ciuki_display_capture,size),4u},
    {"offsetof.ciuki_display_capture.width",__builtin_offsetof(struct ciuki_display_capture,width),8u},
    {"offsetof.ciuki_display_capture.height",__builtin_offsetof(struct ciuki_display_capture,height),12u},
    {"offsetof.ciuki_display_capture.pitch",__builtin_offsetof(struct ciuki_display_capture,pitch),16u},
    {"offsetof.ciuki_display_capture.format",__builtin_offsetof(struct ciuki_display_capture,format),20u},
    {"offsetof.ciuki_display_capture.address",__builtin_offsetof(struct ciuki_display_capture,address),24u},
    {"offsetof.ciuki_display_capture.capacity",__builtin_offsetof(struct ciuki_display_capture,capacity),28u},
    {"offsetof.ciuki_display_capture.bytes",__builtin_offsetof(struct ciuki_display_capture,bytes),32u},
    {"offsetof.ciuki_display_capture.reserved",__builtin_offsetof(struct ciuki_display_capture,reserved),36u},
    {"constant.CIUKI_MONITOR_VERSION",CIUKI_MONITOR_VERSION,2u},
    {"constant.CIUKI_DISPLAY_MAX_MODES",CIUKI_DISPLAY_MAX_MODES,128u},
    {"constant.CIUKI_DISPLAY_MODE_LINEAR",CIUKI_DISPLAY_MODE_LINEAR,1u},       /* fx-hlplay round 5 */
    {"constant.CIUKI_DISPLAY_MODE_X1R5G5B5",CIUKI_DISPLAY_MODE_X1R5G5B5,2u},   /* fx-hlplay round 5 */
    {"constant.CIUKI_DISPLAY_MODE_NATIVE",CIUKI_DISPLAY_MODE_NATIVE,4u},       /* fx-m64true */
    {"constant.CIUKI_DISPLAY_MODE_PREFERRED",CIUKI_DISPLAY_MODE_PREFERRED,8u}, /* fx-m64true */
    {"constant.CIUKI_MONITOR_MAX_TIMINGS",CIUKI_MONITOR_MAX_TIMINGS,128u},
    {"constant.CIUKI_MONITOR_PANEL",CIUKI_MONITOR_PANEL,4u},
    {"constant.CIUKI_MONITOR_ACPI",CIUKI_MONITOR_ACPI,8u},
    {"constant.CIUKI_MONITOR_INCOMPLETE",CIUKI_MONITOR_INCOMPLETE,16u},
    {"constant.CIUKI_MONITOR_PANEL_ACTIVE",CIUKI_MONITOR_PANEL_ACTIVE,32u},
    {"offsetof.ciuki_monitor_info.native_width",__builtin_offsetof(struct ciuki_monitor_info,native_width),3788u},
    {"offsetof.ciuki_monitor_info.native_height",__builtin_offsetof(struct ciuki_monitor_info,native_height),3792u},
    {"constant.CIUKI_MONITOR_EDID_VALID",CIUKI_MONITOR_EDID_VALID,1u},
    {"constant.CIUKI_MONITOR_DDC",CIUKI_MONITOR_DDC,2u},
    {"constant.CIUKI_TIMING_PREFERRED",CIUKI_TIMING_PREFERRED,1u},
    {"constant.CIUKI_TIMING_INTERLACED",CIUKI_TIMING_INTERLACED,2u},
    {"sizeof.ciuki_monitor_timing",sizeof(struct ciuki_monitor_timing),28u},
    {"alignof.ciuki_monitor_timing",_Alignof(struct ciuki_monitor_timing),4u},
    {"offsetof.ciuki_monitor_timing.width",__builtin_offsetof(struct ciuki_monitor_timing,width),0u},
    {"offsetof.ciuki_monitor_timing.height",__builtin_offsetof(struct ciuki_monitor_timing,height),4u},
    {"offsetof.ciuki_monitor_timing.pixel_clock_khz",__builtin_offsetof(struct ciuki_monitor_timing,pixel_clock_khz),8u},
    {"offsetof.ciuki_monitor_timing.horizontal_total",__builtin_offsetof(struct ciuki_monitor_timing,horizontal_total),12u},
    {"offsetof.ciuki_monitor_timing.vertical_total",__builtin_offsetof(struct ciuki_monitor_timing,vertical_total),16u},
    {"offsetof.ciuki_monitor_timing.refresh_millihz",__builtin_offsetof(struct ciuki_monitor_timing,refresh_millihz),20u},
    {"offsetof.ciuki_monitor_timing.flags",__builtin_offsetof(struct ciuki_monitor_timing,flags),24u},
    {"sizeof.ciuki_monitor_info",sizeof(struct ciuki_monitor_info),3796u},
    {"alignof.ciuki_monitor_info",_Alignof(struct ciuki_monitor_info),4u},
    {"offsetof.ciuki_monitor_info.version",__builtin_offsetof(struct ciuki_monitor_info,version),0u},
    {"offsetof.ciuki_monitor_info.size",__builtin_offsetof(struct ciuki_monitor_info,size),4u},
    {"offsetof.ciuki_monitor_info.flags",__builtin_offsetof(struct ciuki_monitor_info,flags),8u},
    {"offsetof.ciuki_monitor_info.manufacturer",__builtin_offsetof(struct ciuki_monitor_info,manufacturer),12u},
    {"offsetof.ciuki_monitor_info.product",__builtin_offsetof(struct ciuki_monitor_info,product),16u},
    {"offsetof.ciuki_monitor_info.serial",__builtin_offsetof(struct ciuki_monitor_info,serial),20u},
    {"offsetof.ciuki_monitor_info.name",__builtin_offsetof(struct ciuki_monitor_info,name),24u},
    {"offsetof.ciuki_monitor_info.manufacture_week",__builtin_offsetof(struct ciuki_monitor_info,manufacture_week),56u},
    {"offsetof.ciuki_monitor_info.manufacture_year",__builtin_offsetof(struct ciuki_monitor_info,manufacture_year),60u},
    {"offsetof.ciuki_monitor_info.minimum_hz",__builtin_offsetof(struct ciuki_monitor_info,minimum_hz),64u},
    {"offsetof.ciuki_monitor_info.maximum_hz",__builtin_offsetof(struct ciuki_monitor_info,maximum_hz),68u},
    {"offsetof.ciuki_monitor_info.timing_count",__builtin_offsetof(struct ciuki_monitor_info,timing_count),72u},
    {"offsetof.ciuki_monitor_info.timings",__builtin_offsetof(struct ciuki_monitor_info,timings),76u},
    {"offsetof.ciuki_monitor_info.edid",__builtin_offsetof(struct ciuki_monitor_info,edid),3660u},
    {"sizeof.ciuki_display_refresh",sizeof(struct ciuki_display_refresh),92u},
    {"constant.CIUKI_DISPLAY_RECOVERY_QUERY",CIUKI_DISPLAY_RECOVERY_QUERY,8u},
    {"constant.CIUKI_DISPLAY_RECOVERY_RETRY",CIUKI_DISPLAY_RECOVERY_RETRY,9u},
    {"constant.CIUKI_DISPLAY_REGISTRY_QUERY",CIUKI_DISPLAY_REGISTRY_QUERY,10u},
    {"constant.CIUKI_DISPLAY_LANGUAGE",CIUKI_DISPLAY_LANGUAGE,11u},
    {"constant.CIUKI_DISPLAY_LANGUAGE_ENGLISH",CIUKI_DISPLAY_LANGUAGE_ENGLISH,0u},
    {"constant.CIUKI_DISPLAY_LANGUAGE_ITALIAN",CIUKI_DISPLAY_LANGUAGE_ITALIAN,1u},
    {"constant.CIUKI_DISPLAY_RECOVERY_VERSION",CIUKI_DISPLAY_RECOVERY_VERSION,1u},
    {"constant.CIUKI_DISPLAY_RECOVERY_NORMAL",CIUKI_DISPLAY_RECOVERY_NORMAL,0u},
    {"constant.CIUKI_DISPLAY_RECOVERY_SAFE",CIUKI_DISPLAY_RECOVERY_SAFE,1u},
    {"constant.CIUKI_DISPLAY_RECOVERY_TEXT",CIUKI_DISPLAY_RECOVERY_TEXT,2u},
    {"constant.CIUKI_DISPLAY_RECOVERY_BLOCKED",CIUKI_DISPLAY_RECOVERY_BLOCKED,3u},
    {"sizeof.ciuki_display_recovery",sizeof(struct ciuki_display_recovery),28u},
    {"alignof.ciuki_display_recovery",_Alignof(struct ciuki_display_recovery),4u},
    {"offsetof.ciuki_display_recovery.version",__builtin_offsetof(struct ciuki_display_recovery,version),0u},
    {"offsetof.ciuki_display_recovery.size",__builtin_offsetof(struct ciuki_display_recovery,size),4u},
    {"offsetof.ciuki_display_recovery.serial",__builtin_offsetof(struct ciuki_display_recovery,serial),8u},
    {"offsetof.ciuki_display_recovery.state",__builtin_offsetof(struct ciuki_display_recovery,state),12u},
    {"offsetof.ciuki_display_recovery.desktop_mode",__builtin_offsetof(struct ciuki_display_recovery,desktop_mode),16u},
    {"offsetof.ciuki_display_recovery.current_mode",__builtin_offsetof(struct ciuki_display_recovery,current_mode),20u},
    {"offsetof.ciuki_display_recovery.error",__builtin_offsetof(struct ciuki_display_recovery,error),24u},
    {"constant.CIUKI_DISPLAY_REFRESH_REQUEST",CIUKI_DISPLAY_REFRESH_REQUEST,7u},
    {"alignof.ciuki_display_refresh",_Alignof(struct ciuki_display_refresh),4u},
    {"offsetof.ciuki_display_refresh.version",__builtin_offsetof(struct ciuki_display_refresh,version),0u},
    {"offsetof.ciuki_display_refresh.size",__builtin_offsetof(struct ciuki_display_refresh,size),4u},
    {"offsetof.ciuki_display_refresh.mode_id",__builtin_offsetof(struct ciuki_display_refresh,mode_id),8u},
    {"offsetof.ciuki_display_refresh.width",__builtin_offsetof(struct ciuki_display_refresh,width),12u},
    {"offsetof.ciuki_display_refresh.height",__builtin_offsetof(struct ciuki_display_refresh,height),16u},
    {"offsetof.ciuki_display_refresh.current_millihz",__builtin_offsetof(struct ciuki_display_refresh,current_millihz),20u},
    {"offsetof.ciuki_display_refresh.supported_count",__builtin_offsetof(struct ciuki_display_refresh,supported_count),24u},
    {"offsetof.ciuki_display_refresh.rates_millihz",__builtin_offsetof(struct ciuki_display_refresh,rates_millihz),28u},
    {"constant.CIUKI_DISPLAY_SCREEN",CIUKI_DISPLAY_SCREEN,2u},
    {"constant.CIUKI_DISPLAY_DPMS",CIUKI_DISPLAY_DPMS,3u},
    {"constant.CIUKI_SCREEN_VERSION",CIUKI_SCREEN_VERSION,1u},
    {"constant.CIUKI_SCREEN_CONFIG",CIUKI_SCREEN_CONFIG,1u},
    {"constant.CIUKI_SCREEN_STATUS",CIUKI_SCREEN_STATUS,2u},
    {"constant.CIUKI_SCREEN_PERSIST",CIUKI_SCREEN_PERSIST,1u},
    {"offsetof.ciuki_screen_control.version",__builtin_offsetof(struct ciuki_screen_control,version),0u},
    {"offsetof.ciuki_screen_control.size",__builtin_offsetof(struct ciuki_screen_control,size),4u},
    {"offsetof.ciuki_screen_control.action",__builtin_offsetof(struct ciuki_screen_control,action),8u},
    {"offsetof.ciuki_screen_control.value",__builtin_offsetof(struct ciuki_screen_control,value),12u},
    {"offsetof.ciuki_screen_control.flags",__builtin_offsetof(struct ciuki_screen_control,flags),16u},
    {"offsetof.ciuki_screen_control.enabled",__builtin_offsetof(struct ciuki_screen_control,enabled),20u},
    {"offsetof.ciuki_screen_control.timeout",__builtin_offsetof(struct ciuki_screen_control,timeout),24u},
    {"offsetof.ciuki_screen_control.saver",__builtin_offsetof(struct ciuki_screen_control,saver),28u},
    {"offsetof.ciuki_screen_control.monitor_seconds",__builtin_offsetof(struct ciuki_screen_control,monitor_seconds),32u},
    {"offsetof.ciuki_screen_control.running",__builtin_offsetof(struct ciuki_screen_control,running),36u},
    {"offsetof.ciuki_screen_control.sequence",__builtin_offsetof(struct ciuki_screen_control,sequence),40u},
    {"offsetof.ciuki_screen_control.command",__builtin_offsetof(struct ciuki_screen_control,command),44u},
    {"offsetof.ciuki_screen_control.argument",__builtin_offsetof(struct ciuki_screen_control,argument),48u},
    {"offsetof.ciuki_screen_control.inhibited",__builtin_offsetof(struct ciuki_screen_control,inhibited),52u},
    {"sizeof.ciuki_screen_control",sizeof(struct ciuki_screen_control),56u},
    {"alignof.ciuki_screen_control",_Alignof(struct ciuki_screen_control),4u},
    {"constant.INPUT_KEYBOARD_SET", INPUT_KEYBOARD_SET, 0x4905u},
    {"sizeof.ciuki_keyboard_settings", sizeof(struct ciuki_keyboard_settings), 16u},
    {"alignof.ciuki_keyboard_settings", _Alignof(struct ciuki_keyboard_settings), 4u},
    {"offsetof.ciuki_keyboard_settings.version", __builtin_offsetof(struct ciuki_keyboard_settings, version), 0u},
    {"offsetof.ciuki_keyboard_settings.size", __builtin_offsetof(struct ciuki_keyboard_settings, size), 4u},
    {"offsetof.ciuki_keyboard_settings.delay", __builtin_offsetof(struct ciuki_keyboard_settings, delay), 8u},
    {"offsetof.ciuki_keyboard_settings.speed", __builtin_offsetof(struct ciuki_keyboard_settings, speed), 12u},
    {"constant.CIUKI_SYS_FILE_INFO", CIUKI_SYS_FILE_INFO, 98u},
    {"constant.MEDIA_GET_LABEL", MEDIA_GET_LABEL, 0x4d18u},
    {"constant.MEDIA_SET_LABEL", MEDIA_SET_LABEL, 0x4d19u},
    {"constant.MEDIA_GET_FORMAT", MEDIA_GET_FORMAT, 0x4d1au},
    {"constant.CIUKI_FORMAT_UNFORMATTED", CIUKI_FORMAT_UNFORMATTED, 2u},
    {"constant.CIUKI_FORMAT_LOW_LEVEL", CIUKI_FORMAT_LOW_LEVEL, 4u},
    {"constant.CIUKI_FORMAT_LONG_LABEL", CIUKI_FORMAT_LONG_LABEL, 8u},
    {"constant.CIUKI_MEDIA_FORMAT_V1_SIZE", CIUKI_MEDIA_FORMAT_V1_SIZE, 52u},
    {"constant.MEDIA_FLOPPY_READ", MEDIA_FLOPPY_READ, 0x4d1cu},
    {"constant.MEDIA_FLOPPY_WRITE", MEDIA_FLOPPY_WRITE, 0x4d1du},
    {"constant.CIUKI_FLOPPY_COMPARE", CIUKI_FLOPPY_COMPARE, 1u},
    {"constant.DISK_PARTITION_ACQUIRE", DISK_PARTITION_ACQUIRE, 0x4409u},
    {"constant.CIUKI_DISK_VOLUME_UNMOUNTED", CIUKI_DISK_VOLUME_UNMOUNTED, 2u},
    {"constant.DISK_PARTITION_FORMAT", DISK_PARTITION_FORMAT, 0x440au},
    {"constant.DISK_PARTITION_RESCAN", DISK_PARTITION_RESCAN, 0x440bu},
    {"constant.DISK_PARTITION_INFO", DISK_PARTITION_INFO, 0x440cu},
    {"constant.DISK_PARTITION_RESIZE", DISK_PARTITION_RESIZE, 0x440du},
    {"constant.CIUKI_RESIZE_QUERY", CIUKI_RESIZE_QUERY, 0u},
    {"constant.CIUKI_RESIZE_APPLY", CIUKI_RESIZE_APPLY, 1u},
    {"constant.CIUKI_RESIZE_SCHEDULE", CIUKI_RESIZE_SCHEDULE, 2u},
    {"constant.CIUKI_RESIZE_CANCEL", CIUKI_RESIZE_CANCEL, 3u},
    {"constant.CIUKI_RESIZE_STATUS", CIUKI_RESIZE_STATUS, 4u},
    {"constant.CIUKI_RESIZE_ABORT", CIUKI_RESIZE_ABORT, 5u},
    {"constant.CIUKI_RESIZE_RESTART", CIUKI_RESIZE_RESTART, 1u},
    {"constant.CIUKI_RESIZE_CLEAN", CIUKI_RESIZE_CLEAN, 2u},
    {"constant.CIUKI_RESIZE_RUNNING", CIUKI_RESIZE_RUNNING, 4u},
    {"constant.CIUKI_RESIZE_SCHEDULED", CIUKI_RESIZE_SCHEDULED, 1u},
    {"constant.CIUKI_RESIZE_COMMITTED", CIUKI_RESIZE_COMMITTED, 2u},
    {"constant.CIUKI_RESIZE_FAILED", CIUKI_RESIZE_FAILED, 3u},
    {"sizeof.ciuki_floppy_image", sizeof(struct ciuki_floppy_image), 32u},
    {"alignof.ciuki_floppy_image", _Alignof(struct ciuki_floppy_image), 4u},
    {"offsetof.ciuki_floppy_image.version", __builtin_offsetof(struct ciuki_floppy_image, version), 0u},
    {"offsetof.ciuki_floppy_image.size", __builtin_offsetof(struct ciuki_floppy_image, size), 4u},
    {"offsetof.ciuki_floppy_image.drive", __builtin_offsetof(struct ciuki_floppy_image, drive), 8u},
    {"offsetof.ciuki_floppy_image.generation", __builtin_offsetof(struct ciuki_floppy_image, generation), 12u},
    {"offsetof.ciuki_floppy_image.sectors", __builtin_offsetof(struct ciuki_floppy_image, sectors), 16u},
    {"offsetof.ciuki_floppy_image.buffer", __builtin_offsetof(struct ciuki_floppy_image, buffer), 20u},
    {"offsetof.ciuki_floppy_image.flags", __builtin_offsetof(struct ciuki_floppy_image, flags), 24u},
    {"offsetof.ciuki_floppy_image.reserved", __builtin_offsetof(struct ciuki_floppy_image, reserved), 28u},
    {"constant.MEDIA_FORMAT", MEDIA_FORMAT, 0x4d1bu},
    {"constant.MEDIA_GET_FORMAT_STATUS", MEDIA_GET_FORMAT_STATUS, 0x4d23u},
    {"constant.MEDIA_CANCEL_FORMAT", MEDIA_CANCEL_FORMAT, 0x4d24u},
    {"constant.CIUKI_FORMAT_IDLE", CIUKI_FORMAT_IDLE, 0u},
    {"constant.CIUKI_FORMAT_RUNNING", CIUKI_FORMAT_RUNNING, 1u},
    {"constant.CIUKI_FORMAT_COMMITTING", CIUKI_FORMAT_COMMITTING, 2u},
    {"constant.CIUKI_FORMAT_DONE", CIUKI_FORMAT_DONE, 3u},
    {"constant.CIUKI_FORMAT_CANCELLED", CIUKI_FORMAT_CANCELLED, 4u},
    {"constant.CIUKI_FORMAT_FAILED", CIUKI_FORMAT_FAILED, 5u},
    {"constant.CIUKI_FORMAT_CANCEL_REQUESTED", CIUKI_FORMAT_CANCEL_REQUESTED, 6u},
    {"constant.CIUKI_FORMAT_PHASE_NONE", CIUKI_FORMAT_PHASE_NONE, 0u},
    {"constant.CIUKI_FORMAT_PHASE_TRACKS", CIUKI_FORMAT_PHASE_TRACKS, 1u},
    {"constant.CIUKI_FORMAT_PHASE_SCAN", CIUKI_FORMAT_PHASE_SCAN, 2u},
    {"constant.CIUKI_FORMAT_PHASE_METADATA", CIUKI_FORMAT_PHASE_METADATA, 3u},
    {"constant.CIUKI_FORMAT_PHASE_COMMIT", CIUKI_FORMAT_PHASE_COMMIT, 4u},
    {"sizeof.ciuki_media_format_status", sizeof(struct ciuki_media_format_status), 48u},
    {"alignof.ciuki_media_format_status", _Alignof(struct ciuki_media_format_status), 4u},
    {"offsetof.ciuki_media_format_status.version", __builtin_offsetof(struct ciuki_media_format_status, version), 0u},
    {"offsetof.ciuki_media_format_status.size", __builtin_offsetof(struct ciuki_media_format_status, size), 4u},
    {"offsetof.ciuki_media_format_status.drive", __builtin_offsetof(struct ciuki_media_format_status, drive), 8u},
    {"offsetof.ciuki_media_format_status.generation", __builtin_offsetof(struct ciuki_media_format_status, generation), 12u},
    {"offsetof.ciuki_media_format_status.state", __builtin_offsetof(struct ciuki_media_format_status, state), 16u},
    {"offsetof.ciuki_media_format_status.phase", __builtin_offsetof(struct ciuki_media_format_status, phase), 20u},
    {"offsetof.ciuki_media_format_status.completed", __builtin_offsetof(struct ciuki_media_format_status, completed), 24u},
    {"offsetof.ciuki_media_format_status.total", __builtin_offsetof(struct ciuki_media_format_status, total), 32u},
    {"offsetof.ciuki_media_format_status.error", __builtin_offsetof(struct ciuki_media_format_status, error), 40u},
    {"offsetof.ciuki_media_format_status.reserved", __builtin_offsetof(struct ciuki_media_format_status, reserved), 44u},
    {"constant.MEDIA_DEFRAG_ANALYZE", MEDIA_DEFRAG_ANALYZE, 0x4d20u},
    {"constant.MEDIA_DEFRAG_STEP", MEDIA_DEFRAG_STEP, 0x4d21u},
    {"constant.CIUKI_DEFRAG_CHECK", CIUKI_DEFRAG_CHECK, 1u},
    {"constant.CIUKI_DEFRAG_STARTUP", CIUKI_DEFRAG_STARTUP, 2u},
    {"constant.CIUKI_CONVERT_NEXT_BOOT", CIUKI_CONVERT_NEXT_BOOT, 1u},
    {"offsetof.ciuki_media_defrag.placement", __builtin_offsetof(struct ciuki_media_defrag, placement), 56u},
    {"offsetof.ciuki_media_defrag.profiled", __builtin_offsetof(struct ciuki_media_defrag, profiled), 60u},
    {"constant.CIUKI_DEFRAG_CELLS", CIUKI_DEFRAG_CELLS, 128u},
    {"constant.CIUKI_DEFRAG_FREE", CIUKI_DEFRAG_FREE, 1u},
    {"constant.CIUKI_DEFRAG_USED", CIUKI_DEFRAG_USED, 2u},
    {"constant.CIUKI_DEFRAG_FRAGMENTED", CIUKI_DEFRAG_FRAGMENTED, 4u},
    {"constant.CIUKI_DEFRAG_DIRECTORY", CIUKI_DEFRAG_DIRECTORY, 8u},
    {"constant.CIUKI_DEFRAG_BAD", CIUKI_DEFRAG_BAD, 16u},
    {"constant.MEDIA_GET_CONVERT", MEDIA_GET_CONVERT, 0x4d1eu},
    {"constant.MEDIA_CONVERT", MEDIA_CONVERT, 0x4d1fu},
    {"sizeof.ciuki_media_defrag", sizeof(struct ciuki_media_defrag), 192u},
#if UINTPTR_MAX == UINT32_MAX
    {"alignof.ciuki_media_defrag", _Alignof(struct ciuki_media_defrag), 4u},
#else
    {"alignof.ciuki_media_defrag", 4u, 4u}, /* native u64 alignment differs; target JSON remains checked */
#endif
    {"offsetof.ciuki_media_defrag.version", __builtin_offsetof(struct ciuki_media_defrag, version), 0u},
    {"offsetof.ciuki_media_defrag.size", __builtin_offsetof(struct ciuki_media_defrag, size), 4u},
    {"offsetof.ciuki_media_defrag.drive", __builtin_offsetof(struct ciuki_media_defrag, drive), 8u},
    {"offsetof.ciuki_media_defrag.generation", __builtin_offsetof(struct ciuki_media_defrag, generation), 12u},
    {"offsetof.ciuki_media_defrag.sequence", __builtin_offsetof(struct ciuki_media_defrag, sequence), 16u},
    {"offsetof.ciuki_media_defrag.flags", __builtin_offsetof(struct ciuki_media_defrag, flags), 24u},
    {"offsetof.ciuki_media_defrag.ordinal", __builtin_offsetof(struct ciuki_media_defrag, ordinal), 28u},
    {"offsetof.ciuki_media_defrag.files", __builtin_offsetof(struct ciuki_media_defrag, files), 32u},
    {"offsetof.ciuki_media_defrag.fragmented", __builtin_offsetof(struct ciuki_media_defrag, fragmented), 36u},
    {"offsetof.ciuki_media_defrag.clusters", __builtin_offsetof(struct ciuki_media_defrag, clusters), 40u},
    {"offsetof.ciuki_media_defrag.free_clusters", __builtin_offsetof(struct ciuki_media_defrag, free_clusters), 44u},
    {"offsetof.ciuki_media_defrag.moved", __builtin_offsetof(struct ciuki_media_defrag, moved), 48u},
    {"offsetof.ciuki_media_defrag.finished", __builtin_offsetof(struct ciuki_media_defrag, finished), 52u},
    {"offsetof.ciuki_media_defrag.map", __builtin_offsetof(struct ciuki_media_defrag, map), 64u},
    {"sizeof.ciuki_media_convert", sizeof(struct ciuki_media_convert), 32u},
    {"alignof.ciuki_media_convert", _Alignof(struct ciuki_media_convert), 4u},
    {"offsetof.ciuki_media_convert.version", __builtin_offsetof(struct ciuki_media_convert, version), 0u},
    {"offsetof.ciuki_media_convert.size", __builtin_offsetof(struct ciuki_media_convert, size), 4u},
    {"offsetof.ciuki_media_convert.drive", __builtin_offsetof(struct ciuki_media_convert, drive), 8u},
    {"offsetof.ciuki_media_convert.generation", __builtin_offsetof(struct ciuki_media_convert, generation), 12u},
    {"offsetof.ciuki_media_convert.cluster_bytes", __builtin_offsetof(struct ciuki_media_convert, cluster_bytes), 16u},
    {"offsetof.ciuki_media_convert.filesystem", __builtin_offsetof(struct ciuki_media_convert, filesystem), 20u},
    {"offsetof.ciuki_media_convert.sectors", __builtin_offsetof(struct ciuki_media_convert, sectors), 24u},
    {"offsetof.ciuki_media_convert.reserved", __builtin_offsetof(struct ciuki_media_convert, reserved), 28u},
    {"constant.CIUKI_FORMAT_QUICK", CIUKI_FORMAT_QUICK, 1u},
    {"constant.CIUKI_FORMAT_FAT12", CIUKI_FORMAT_FAT12, 1u},
    {"constant.CIUKI_FORMAT_FAT16", CIUKI_FORMAT_FAT16, 2u},
    {"constant.CIUKI_FORMAT_FAT32", CIUKI_FORMAT_FAT32, 4u},
    {"constant.CIUKI_FORMAT_EXFAT", CIUKI_FORMAT_EXFAT, 8u},
    {"constant.CIUKI_FORMAT_FS_EXFAT", CIUKI_FORMAT_FS_EXFAT, 64u},
    {"sizeof.ciuki_media_format", sizeof(struct ciuki_media_format), 104u},
    {"alignof.ciuki_media_format", _Alignof(struct ciuki_media_format), 4u},
    {"offsetof.ciuki_media_format.version", __builtin_offsetof(struct ciuki_media_format, version), 0u},
    {"offsetof.ciuki_media_format.size", __builtin_offsetof(struct ciuki_media_format, size), 4u},
    {"offsetof.ciuki_media_format.drive", __builtin_offsetof(struct ciuki_media_format, drive), 8u},
    {"offsetof.ciuki_media_format.generation", __builtin_offsetof(struct ciuki_media_format, generation), 12u},
    {"offsetof.ciuki_media_format.filesystem", __builtin_offsetof(struct ciuki_media_format, filesystem), 16u},
    {"offsetof.ciuki_media_format.flags", __builtin_offsetof(struct ciuki_media_format, flags), 20u},
    {"offsetof.ciuki_media_format.sectors", __builtin_offsetof(struct ciuki_media_format, sectors), 24u},
    {"offsetof.ciuki_media_format.cluster_bytes", __builtin_offsetof(struct ciuki_media_format, cluster_bytes), 28u},
    {"offsetof.ciuki_media_format.supported_filesystems", __builtin_offsetof(struct ciuki_media_format, supported_filesystems), 32u},
    {"offsetof.ciuki_media_format.label", __builtin_offsetof(struct ciuki_media_format, label), 36u},
    {"offsetof.ciuki_media_format.reserved", __builtin_offsetof(struct ciuki_media_format, reserved), 48u},
    {"offsetof.ciuki_media_format.long_label", __builtin_offsetof(struct ciuki_media_format, long_label), 52u},
    {"offsetof.ciuki_media_format.total_sectors", __builtin_offsetof(struct ciuki_media_format, total_sectors), 96u},
    {"constant.CIUKI_MEDIA_LABEL_READ_ONLY", CIUKI_MEDIA_LABEL_READ_ONLY, 1u},
    {"constant.CIUKI_MEDIA_LABEL_MAX", CIUKI_MEDIA_LABEL_MAX, 11u},
    {"constant.CIUKI_MEDIA_LABEL_LONG", CIUKI_MEDIA_LABEL_LONG, 2u},
    {"constant.CIUKI_MEDIA_LABEL_NTFS_MAX", CIUKI_MEDIA_LABEL_NTFS_MAX, 32u},
    {"constant.CIUKI_MEDIA_LABEL_V1_SIZE", CIUKI_MEDIA_LABEL_V1_SIZE, 32u},
    {"constant.MEDIA_GET_PAGER", MEDIA_GET_PAGER, 0x4d25u},
    {"constant.CIUKI_PAGER_STATUS_VERSION", CIUKI_PAGER_STATUS_VERSION, 1u},
    {"constant.CIUKI_PAGER_OFF", CIUKI_PAGER_OFF, 0u},
    {"constant.CIUKI_PAGER_ACTIVE", CIUKI_PAGER_ACTIVE, 1u},
    {"constant.CIUKI_PAGER_QUIESCED", CIUKI_PAGER_QUIESCED, 2u},
    {"constant.CIUKI_PAGER_FAILED", CIUKI_PAGER_FAILED, 3u},
    {"sizeof.ciuki_pager_status", sizeof(struct ciuki_pager_status), 44u},
    {"alignof.ciuki_pager_status", _Alignof(struct ciuki_pager_status), 4u},
    {"offsetof.ciuki_pager_status.version", __builtin_offsetof(struct ciuki_pager_status, version), 0u},
    {"offsetof.ciuki_pager_status.size", __builtin_offsetof(struct ciuki_pager_status, size), 4u},
    {"offsetof.ciuki_pager_status.state", __builtin_offsetof(struct ciuki_pager_status, state), 8u},
    {"offsetof.ciuki_pager_status.drive", __builtin_offsetof(struct ciuki_pager_status, drive), 12u},
    {"offsetof.ciuki_pager_status.capacity_pages", __builtin_offsetof(struct ciuki_pager_status, capacity_pages), 16u},
    {"offsetof.ciuki_pager_status.used_pages", __builtin_offsetof(struct ciuki_pager_status, used_pages), 20u},
    {"offsetof.ciuki_pager_status.free_pages", __builtin_offsetof(struct ciuki_pager_status, free_pages), 24u},
    {"offsetof.ciuki_pager_status.reserved_pages", __builtin_offsetof(struct ciuki_pager_status, reserved_pages), 28u},
    {"offsetof.ciuki_pager_status.min_kib", __builtin_offsetof(struct ciuki_pager_status, min_kib), 32u},
    {"offsetof.ciuki_pager_status.max_kib", __builtin_offsetof(struct ciuki_pager_status, max_kib), 36u},
    {"offsetof.ciuki_pager_status.error", __builtin_offsetof(struct ciuki_pager_status, error), 40u},
    {"constant.CIUKI_FILE_INFO_REMOVE_MATCH", CIUKI_FILE_INFO_REMOVE_MATCH, 3u},
    {"sizeof.ciuki_file_remove", sizeof(struct ciuki_file_remove), 48u},
    {"alignof.ciuki_file_remove", _Alignof(struct ciuki_file_remove), 4u},
    {"offsetof.ciuki_file_remove.version", __builtin_offsetof(struct ciuki_file_remove, version), 0u},
    {"offsetof.ciuki_file_remove.size", __builtin_offsetof(struct ciuki_file_remove, size), 4u},
    {"offsetof.ciuki_file_remove.operation", __builtin_offsetof(struct ciuki_file_remove, operation), 8u},
    {"offsetof.ciuki_file_remove.attributes", __builtin_offsetof(struct ciuki_file_remove, attributes), 12u},
    {"offsetof.ciuki_file_remove.device", __builtin_offsetof(struct ciuki_file_remove, device), 16u},
    {"offsetof.ciuki_file_remove.mode", __builtin_offsetof(struct ciuki_file_remove, mode), 20u},
    {"offsetof.ciuki_file_remove.inode", __builtin_offsetof(struct ciuki_file_remove, inode), 24u},
    {"offsetof.ciuki_file_remove.file_size", __builtin_offsetof(struct ciuki_file_remove, file_size), 32u},
    {"offsetof.ciuki_file_remove.modified", __builtin_offsetof(struct ciuki_file_remove, modified), 40u},
    {"constant.CIUKI_FILE_INFO_VERSION", CIUKI_FILE_INFO_VERSION, 1u},
    {"constant.CIUKI_FILE_INFO_GET", CIUKI_FILE_INFO_GET, 0u},
    {"constant.CIUKI_FILE_INFO_SET", CIUKI_FILE_INFO_SET, 1u},
    {"constant.CIUKI_ATTR_READONLY", CIUKI_ATTR_READONLY, 0x01u},
    {"constant.CIUKI_ATTR_HIDDEN", CIUKI_ATTR_HIDDEN, 0x02u},
    {"constant.CIUKI_ATTR_SYSTEM", CIUKI_ATTR_SYSTEM, 0x04u},
    {"constant.CIUKI_ATTR_DIRECTORY", CIUKI_ATTR_DIRECTORY, 0x10u},
    {"constant.CIUKI_ATTR_ARCHIVE", CIUKI_ATTR_ARCHIVE, 0x20u},
    {"constant.CIUKI_ATTR_SETTABLE", CIUKI_ATTR_SETTABLE, 0x27u},
    {"constant.CIUKI_ATTR_COMPRESSED", CIUKI_ATTR_COMPRESSED, 0x800u},
    {"constant.CIUKI_ATTR_ENCRYPTED", CIUKI_ATTR_ENCRYPTED, 0x4000u},
    {"constant.CIUKI_FILE_INFO_ATTRIBUTES", CIUKI_FILE_INFO_ATTRIBUTES, 1u},
    {"constant.CIUKI_FILE_INFO_CREATED", CIUKI_FILE_INFO_CREATED, 2u},
    {"constant.CIUKI_FILE_INFO_ACCESSED", CIUKI_FILE_INFO_ACCESSED, 4u},
    {"constant.CIUKI_FILE_INFO_MODIFIED", CIUKI_FILE_INFO_MODIFIED, 8u},
    {"constant.CIUKI_FILE_INFO_SHORT_NAME", CIUKI_FILE_INFO_SHORT_NAME, 16u},
    {"constant.CIUKI_FILE_INFO_ALLOCATED", CIUKI_FILE_INFO_ALLOCATED, 32u},
    {"constant.CIUKI_FILE_INFO_COMPRESSION", CIUKI_FILE_INFO_COMPRESSION, 64u},
    {"constant.CIUKI_FILE_INFO_COMPRESSION_FORCE", CIUKI_FILE_INFO_COMPRESSION_FORCE, 128u},
    {"constant.CIUKI_FILE_INFO_COMPRESSION_STEP", CIUKI_FILE_INFO_COMPRESSION_STEP, 4u},
    {"constant.CIUKI_COMPRESSION_STEP_COMPRESS", CIUKI_COMPRESSION_STEP_COMPRESS, 1u},
    {"constant.CIUKI_COMPRESSION_STEP_FORCE", CIUKI_COMPRESSION_STEP_FORCE, 2u},
    {"constant.CIUKI_COMPRESSION_STEP_DONE", CIUKI_COMPRESSION_STEP_DONE, 1u},
    {"constant.CIUKI_COMPRESSION_STEP_UNITS", CIUKI_COMPRESSION_STEP_UNITS, 32u},
    {"constant.CIUKI_COMPRESSION_STEP_UNITS_MAX", CIUKI_COMPRESSION_STEP_UNITS_MAX, 256u},
    {"sizeof.ciuki_compression_step", sizeof(struct ciuki_compression_step), 40u},
    {"alignof.ciuki_compression_step", _Alignof(struct ciuki_compression_step), 4u},
    {"offsetof.ciuki_compression_step.version", __builtin_offsetof(struct ciuki_compression_step, version), 0u},
    {"offsetof.ciuki_compression_step.size", __builtin_offsetof(struct ciuki_compression_step, size), 4u},
    {"offsetof.ciuki_compression_step.operation", __builtin_offsetof(struct ciuki_compression_step, operation), 8u},
    {"offsetof.ciuki_compression_step.flags", __builtin_offsetof(struct ciuki_compression_step, flags), 12u},
    {"offsetof.ciuki_compression_step.position", __builtin_offsetof(struct ciuki_compression_step, position), 16u},
    {"offsetof.ciuki_compression_step.total", __builtin_offsetof(struct ciuki_compression_step, total), 24u},
    {"offsetof.ciuki_compression_step.units", __builtin_offsetof(struct ciuki_compression_step, units), 32u},
    {"offsetof.ciuki_compression_step.state", __builtin_offsetof(struct ciuki_compression_step, state), 36u},
    {"constant.CIUKI_FILE_INFO_HOLDER", CIUKI_FILE_INFO_HOLDER, 5u},
    {"constant.CIUKI_HOLDER_NONE", CIUKI_HOLDER_NONE, 0u},
    {"constant.CIUKI_HOLDER_OPEN", CIUKI_HOLDER_OPEN, 1u},
    {"constant.CIUKI_HOLDER_CWD", CIUKI_HOLDER_CWD, 2u},
    {"constant.CIUKI_HOLDER_LEGACY", CIUKI_HOLDER_LEGACY, 3u},
    {"constant.CIUKI_HOLDER_LEGACY_CWD", CIUKI_HOLDER_LEGACY_CWD, 4u},
    {"constant.CIUKI_HOLDER_DELETE", CIUKI_HOLDER_DELETE, 5u},
    {"constant.CIUKI_HOLDER_REFERENCE", CIUKI_HOLDER_REFERENCE, 6u},
    {"constant.CIUKI_HOLDER_PIN", CIUKI_HOLDER_PIN, 7u},
    {"constant.CIUKI_HOLDER_ERROR", CIUKI_HOLDER_ERROR, 8u},
    {"constant.CIUKI_HOLDER_OWNER_UNKNOWN", CIUKI_HOLDER_OWNER_UNKNOWN, 0u},
    {"constant.CIUKI_HOLDER_OWNER_NATIVE", CIUKI_HOLDER_OWNER_NATIVE, 1u},
    {"constant.CIUKI_HOLDER_OWNER_WIN32", CIUKI_HOLDER_OWNER_WIN32, 2u},
    {"constant.CIUKI_HOLDER_OWNER_DOS", CIUKI_HOLDER_OWNER_DOS, 3u},
    {"constant.CIUKI_HOLDER_OWNER_KERNEL", CIUKI_HOLDER_OWNER_KERNEL, 4u},
    {"sizeof.ciuki_file_holder", sizeof(struct ciuki_file_holder), 104u},
    {"alignof.ciuki_file_holder", _Alignof(struct ciuki_file_holder), 4u},
    {"offsetof.ciuki_file_holder.version", __builtin_offsetof(struct ciuki_file_holder, version), 0u},
    {"offsetof.ciuki_file_holder.size", __builtin_offsetof(struct ciuki_file_holder, size), 4u},
    {"offsetof.ciuki_file_holder.operation", __builtin_offsetof(struct ciuki_file_holder, operation), 8u},
    {"offsetof.ciuki_file_holder.kind", __builtin_offsetof(struct ciuki_file_holder, kind), 12u},
    {"offsetof.ciuki_file_holder.pid", __builtin_offsetof(struct ciuki_file_holder, pid), 16u},
    {"offsetof.ciuki_file_holder.owner", __builtin_offsetof(struct ciuki_file_holder, owner), 20u},
    {"offsetof.ciuki_file_holder.process", __builtin_offsetof(struct ciuki_file_holder, process), 24u},
    {"offsetof.ciuki_file_holder.object", __builtin_offsetof(struct ciuki_file_holder, object), 56u},
    {"constant.CIUKI_FILE_INFO_LINK", CIUKI_FILE_INFO_LINK, 6u},
    {"constant.CIUKI_LINK_OTHER", CIUKI_LINK_OTHER, 0u},
    {"constant.CIUKI_LINK_JUNCTION", CIUKI_LINK_JUNCTION, 1u},
    {"constant.CIUKI_LINK_SYMBOLIC", CIUKI_LINK_SYMBOLIC, 2u},
    {"constant.CIUKI_LINK_RELATIVE", CIUKI_LINK_RELATIVE, 1u},
    {"constant.CIUKI_LINK_REACHABLE", CIUKI_LINK_REACHABLE, 2u},
    {"constant.CIUKI_LINK_TEXT", CIUKI_LINK_TEXT, 780u},
    {"sizeof.ciuki_file_link", sizeof(struct ciuki_file_link), 1584u},
    {"alignof.ciuki_file_link", _Alignof(struct ciuki_file_link), 4u},
    {"offsetof.ciuki_file_link.version", __builtin_offsetof(struct ciuki_file_link, version), 0u},
    {"offsetof.ciuki_file_link.size", __builtin_offsetof(struct ciuki_file_link, size), 4u},
    {"offsetof.ciuki_file_link.operation", __builtin_offsetof(struct ciuki_file_link, operation), 8u},
    {"offsetof.ciuki_file_link.tag", __builtin_offsetof(struct ciuki_file_link, tag), 12u},
    {"offsetof.ciuki_file_link.kind", __builtin_offsetof(struct ciuki_file_link, kind), 16u},
    {"offsetof.ciuki_file_link.flags", __builtin_offsetof(struct ciuki_file_link, flags), 20u},
    {"offsetof.ciuki_file_link.target", __builtin_offsetof(struct ciuki_file_link, target), 24u},
    {"offsetof.ciuki_file_link.path", __builtin_offsetof(struct ciuki_file_link, path), 804u},
    {"constant.CIUKI_FILE_INFO_SETTABLE", CIUKI_FILE_INFO_SETTABLE, 15u},
    {"constant.CIUKI_FILE_INFO_READ_ONLY_MEDIUM", CIUKI_FILE_INFO_READ_ONLY_MEDIUM, 1u},
    {"constant.CIUKI_FILE_INFO_VOLUME_ROOT", CIUKI_FILE_INFO_VOLUME_ROOT, 2u},
    {"constant.CIUKI_SHORT_NAME_MAX", CIUKI_SHORT_NAME_MAX, 16u},
    {"constant.CIUKI_SYS_RECOVERY", CIUKI_SYS_RECOVERY, 99u},
    {"constant.CIUKI_RECOVERY_VERSION", CIUKI_RECOVERY_VERSION, 1u},
    {"constant.CIUKI_RECOVERY_STATUS", CIUKI_RECOVERY_STATUS, 0u},
    {"constant.CIUKI_RECOVERY_SET", CIUKI_RECOVERY_SET, 1u},
    {"constant.CIUKI_RECOVERY_ENABLE", CIUKI_RECOVERY_ENABLE, 2u},
    {"constant.CIUKI_RECOVERY_SCANDISK", CIUKI_RECOVERY_SCANDISK, 3u},
    {"constant.CIUKI_RECOVERY_REPORT", CIUKI_RECOVERY_REPORT, 4u},
    {"constant.CIUKI_RECOVERY_SCAN_PROGRESS", CIUKI_RECOVERY_SCAN_PROGRESS, 14u},
    {"constant.CIUKI_SCAN_PROGRESS_VERSION", CIUKI_SCAN_PROGRESS_VERSION, 1u},
    {"constant.CIUKI_SCAN_QUERY", CIUKI_SCAN_QUERY, 0u},
    {"constant.CIUKI_SCAN_SKIP", CIUKI_SCAN_SKIP, 1u},
    {"constant.CIUKI_SCAN_START", CIUKI_SCAN_START, 2u},
    {"constant.CIUKI_SCAN_IDLE", CIUKI_SCAN_IDLE, 0u},
    {"constant.CIUKI_SCAN_CHECKING", CIUKI_SCAN_CHECKING, 1u},
    {"constant.CIUKI_SCAN_SKIPPED", CIUKI_SCAN_SKIPPED, 2u},
    {"constant.CIUKI_SCAN_READY", CIUKI_SCAN_READY, 3u},
    {"constant.CIUKI_SCAN_FAILED", CIUKI_SCAN_FAILED, 4u},
    {"sizeof.ciuki_scan_progress", sizeof(struct ciuki_scan_progress), 32u},
    {"alignof.ciuki_scan_progress", _Alignof(struct ciuki_scan_progress), 4u},
    {"offsetof.ciuki_scan_progress.version", __builtin_offsetof(struct ciuki_scan_progress, version), 0u},
    {"offsetof.ciuki_scan_progress.size", __builtin_offsetof(struct ciuki_scan_progress, size), 4u},
    {"offsetof.ciuki_scan_progress.drive", __builtin_offsetof(struct ciuki_scan_progress, drive), 8u},
    {"offsetof.ciuki_scan_progress.action", __builtin_offsetof(struct ciuki_scan_progress, action), 12u},
    {"offsetof.ciuki_scan_progress.state", __builtin_offsetof(struct ciuki_scan_progress, state), 16u},
    {"offsetof.ciuki_scan_progress.percent", __builtin_offsetof(struct ciuki_scan_progress, percent), 20u},
    {"offsetof.ciuki_scan_progress.elapsed_ms", __builtin_offsetof(struct ciuki_scan_progress, elapsed_ms), 24u},
    {"offsetof.ciuki_scan_progress.result", __builtin_offsetof(struct ciuki_scan_progress, result), 28u},
    {"constant.CIUKI_RECOVERY_VALID", CIUKI_RECOVERY_VALID, 1u},
    {"constant.CIUKI_RECOVERY_AUTHORITY", CIUKI_RECOVERY_AUTHORITY, 2u},
    {"constant.CIUKI_RECOVERY_COMPLETE", CIUKI_RECOVERY_COMPLETE, 4u},
    {"constant.CIUKI_RECOVERY_CLASSES", CIUKI_RECOVERY_CLASSES, 8u},
    {"constant.CIUKI_RECOVERY_DISPLAY", CIUKI_RECOVERY_DISPLAY, 0x01u},
    {"constant.CIUKI_RECOVERY_SOUND", CIUKI_RECOVERY_SOUND, 0x02u},
    {"constant.CIUKI_RECOVERY_NETWORK", CIUKI_RECOVERY_NETWORK, 0x04u},
    {"constant.CIUKI_RECOVERY_USB", CIUKI_RECOVERY_USB, 0x08u},
    {"constant.CIUKI_RECOVERY_PORTS", CIUKI_RECOVERY_PORTS, 0x10u},
    {"constant.CIUKI_RECOVERY_POWER", CIUKI_RECOVERY_POWER, 0x20u},
    {"constant.CIUKI_RECOVERY_STARTUP", CIUKI_RECOVERY_STARTUP, 0x40u},
    {"constant.CIUKI_RECOVERY_CLASS_MASK", CIUKI_RECOVERY_CLASS_MASK, 0x7Fu},
    {"constant.CIUKI_RECOVERY_REQ_SCANDISK", CIUKI_RECOVERY_REQ_SCANDISK, 1u},
    {"constant.CIUKI_RECOVERY_REQ_THOROUGH", CIUKI_RECOVERY_REQ_THOROUGH, 2u},
    {"constant.CIUKI_RECOVERY_REQ_MENU", CIUKI_RECOVERY_REQ_MENU, 4u},
    {"constant.CIUKI_BOOT_SAFE_MODE", CIUKI_BOOT_SAFE_MODE, 0x00000001u},
    {"constant.CIUKI_BOOT_VERBOSE", CIUKI_BOOT_VERBOSE, 0x00000800u},
    {"constant.CIUKI_BOOT_HW_CHECK", CIUKI_BOOT_HW_CHECK, 0x00002000u},
    {"constant.CIUKI_BOOT_FAILED", CIUKI_BOOT_FAILED, 0x00008000u},
    {"constant.CIUKI_BOOT_STEP", CIUKI_BOOT_STEP, 0x00010000u},
    {"constant.CIUKI_BOOT_CMD_ONLY", CIUKI_BOOT_CMD_ONLY, 0x00020000u},
    {"constant.CIUKI_BOOT_SAFE_STORAGE", CIUKI_BOOT_SAFE_STORAGE, 0x00040000u},
    {"constant.CIUKI_BOOT_SCANDISK", CIUKI_BOOT_SCANDISK, 0x00080000u},
    {"constant.CIUKI_BOOT_SCANDISK_SKIP", CIUKI_BOOT_SCANDISK_SKIP, 0x00100000u},
    {"constant.CIUKI_BOOT_MENU_SHOWN", CIUKI_BOOT_MENU_SHOWN, 0x00400000u},
    {"constant.CIUKI_BOOT_SKIP_SHIFT", CIUKI_BOOT_SKIP_SHIFT, 24u},
    {"constant.CIUKI_SCANDISK_VERSION", CIUKI_SCANDISK_VERSION, 1u},
    {"constant.CIUKI_SCANDISK_FIX", CIUKI_SCANDISK_FIX, 0x0001u},
    {"constant.CIUKI_SCANDISK_THOROUGH", CIUKI_SCANDISK_THOROUGH, 0x0002u},
    {"constant.CIUKI_SCANDISK_FREE_LOST", CIUKI_SCANDISK_FREE_LOST, 0x0004u},
    {"constant.CIUKI_SCANDISK_NO_COPY", CIUKI_SCANDISK_NO_COPY, 0x0008u},
    {"constant.CIUKI_SCANDISK_RAN", CIUKI_SCANDISK_RAN, 0x0100u},
    {"constant.CIUKI_SCANDISK_AT_START", CIUKI_SCANDISK_AT_START, 0x0200u},
    {"constant.CIUKI_SCANDISK_ERRORS", CIUKI_SCANDISK_ERRORS, 0x0400u},
    {"constant.CIUKI_SCANDISK_FIXED", CIUKI_SCANDISK_FIXED, 0x0800u},
    {"constant.CIUKI_SCANDISK_SCHEDULED", CIUKI_SCANDISK_SCHEDULED, 0x1000u},
    {"constant.CIUKI_SCANDISK_DIRTY", CIUKI_SCANDISK_DIRTY, 0x2000u},
    {"constant.CIUKI_SCANDISK_HARD_ERROR", CIUKI_SCANDISK_HARD_ERROR, 0x4000u},
    {"constant.CIUKI_SCANDISK_TRUNCATED", CIUKI_SCANDISK_TRUNCATED, 0x8000u},
    {"sizeof.ciuki_recovery_status", sizeof(struct ciuki_recovery_status), 72u},
    {"alignof.ciuki_recovery_status", _Alignof(struct ciuki_recovery_status), 4u},
    {"offsetof.ciuki_recovery_status.version", __builtin_offsetof(struct ciuki_recovery_status, version), 0u},
    {"offsetof.ciuki_recovery_status.size", __builtin_offsetof(struct ciuki_recovery_status, size), 4u},
    {"offsetof.ciuki_recovery_status.flags", __builtin_offsetof(struct ciuki_recovery_status, flags), 8u},
    {"offsetof.ciuki_recovery_status.boot_flags", __builtin_offsetof(struct ciuki_recovery_status, boot_flags), 12u},
    {"offsetof.ciuki_recovery_status.disabled", __builtin_offsetof(struct ciuki_recovery_status, disabled), 16u},
    {"offsetof.ciuki_recovery_status.skipped", __builtin_offsetof(struct ciuki_recovery_status, skipped), 17u},
    {"offsetof.ciuki_recovery_status.newly_skipped", __builtin_offsetof(struct ciuki_recovery_status, newly_skipped), 18u},
    {"offsetof.ciuki_recovery_status.request", __builtin_offsetof(struct ciuki_recovery_status, request), 19u},
    {"offsetof.ciuki_recovery_status.failures", __builtin_offsetof(struct ciuki_recovery_status, failures), 20u},
    {"offsetof.ciuki_recovery_status.blamed", __builtin_offsetof(struct ciuki_recovery_status, blamed), 21u},
    {"offsetof.ciuki_recovery_status.active", __builtin_offsetof(struct ciuki_recovery_status, active), 22u},
    {"offsetof.ciuki_recovery_status.reserved", __builtin_offsetof(struct ciuki_recovery_status, reserved), 23u},
    {"offsetof.ciuki_recovery_status.fail_count", __builtin_offsetof(struct ciuki_recovery_status, fail_count), 24u},
    {"offsetof.ciuki_recovery_status.boots", __builtin_offsetof(struct ciuki_recovery_status, boots), 32u},
    {"offsetof.ciuki_recovery_status.completed", __builtin_offsetof(struct ciuki_recovery_status, completed), 36u},
    {"offsetof.ciuki_recovery_status.skipped_at", __builtin_offsetof(struct ciuki_recovery_status, skipped_at), 40u},
    {"constant.CIUKI_RECOVERY_HANG", CIUKI_RECOVERY_HANG, 15u},
    {"constant.CIUKI_RECOVERY_HANG_PROVOKE", CIUKI_RECOVERY_HANG_PROVOKE, 16u},
    {"constant.CIUKI_HANG_PROVOKE_SOFT", CIUKI_HANG_PROVOKE_SOFT, 1u},
    {"constant.CIUKI_HANG_PROVOKE_HARD", CIUKI_HANG_PROVOKE_HARD, 2u},
    {"constant.CIUKI_HANG_VERSION", CIUKI_HANG_VERSION, 1u},
    {"constant.CIUKI_HANG_VALID", CIUKI_HANG_VALID, 1u},
    {"constant.CIUKI_HANG_TCO", CIUKI_HANG_TCO, 2u},
    {"constant.CIUKI_HANG_NMI", CIUKI_HANG_NMI, 4u},
    {"constant.CIUKI_HANG_BOOT_STS", CIUKI_HANG_BOOT_STS, 8u},
    {"constant.CIUKI_HANG_END_UNKNOWN", CIUKI_HANG_END_UNKNOWN, 0u},
    {"constant.CIUKI_HANG_END_CLEAN", CIUKI_HANG_END_CLEAN, 1u},
    {"constant.CIUKI_HANG_END_WATCHDOG", CIUKI_HANG_END_WATCHDOG, 2u},
    {"constant.CIUKI_HANG_END_UNCLEAN", CIUKI_HANG_END_UNCLEAN, 3u},
    {"constant.CIUKI_HANG_TEXT_MAX", CIUKI_HANG_TEXT_MAX, 128u},
    {"sizeof.ciuki_hang_report", sizeof(struct ciuki_hang_report), 160u},
    {"alignof.ciuki_hang_report", _Alignof(struct ciuki_hang_report), 4u},
    {"offsetof.ciuki_hang_report.version", __builtin_offsetof(struct ciuki_hang_report, version), 0u},
    {"offsetof.ciuki_hang_report.size", __builtin_offsetof(struct ciuki_hang_report, size), 4u},
    {"offsetof.ciuki_hang_report.flags", __builtin_offsetof(struct ciuki_hang_report, flags), 8u},
    {"offsetof.ciuki_hang_report.end", __builtin_offsetof(struct ciuki_hang_report, end), 12u},
    {"offsetof.ciuki_hang_report.phase", __builtin_offsetof(struct ciuki_hang_report, phase), 16u},
    {"offsetof.ciuki_hang_report.event", __builtin_offsetof(struct ciuki_hang_report, event), 20u},
    {"offsetof.ciuki_hang_report.lockups", __builtin_offsetof(struct ciuki_hang_report, lockups), 24u},
    {"offsetof.ciuki_hang_report.stalls", __builtin_offsetof(struct ciuki_hang_report, stalls), 28u},
    {"offsetof.ciuki_hang_report.text", __builtin_offsetof(struct ciuki_hang_report, text), 32u},
    /* fx-hungdump: call 99 op TASK_DUMP (the task-state dump). */
    {"constant.CIUKI_RECOVERY_TASK_DUMP", CIUKI_RECOVERY_TASK_DUMP, 17u},
    {"constant.CIUKI_TASK_DUMP_VERSION", CIUKI_TASK_DUMP_VERSION, 1u},
    {"constant.CIUKI_TASK_DUMP_BLOCKED", CIUKI_TASK_DUMP_BLOCKED, 0x0001u},
    {"constant.CIUKI_TASK_DUMP_LOG", CIUKI_TASK_DUMP_LOG, 0x0002u},
    {"constant.CIUKI_TASK_DUMP_LOGGED", CIUKI_TASK_DUMP_LOGGED, 0x0100u},
    {"constant.CIUKI_TASK_DUMP_TRUNCATED", CIUKI_TASK_DUMP_TRUNCATED, 0x0200u},
    {"constant.CIUKI_TASK_DUMP_TEXT_MAX", CIUKI_TASK_DUMP_TEXT_MAX, 65536u},
    {"sizeof.ciuki_task_dump", sizeof(struct ciuki_task_dump), 48u},
    {"alignof.ciuki_task_dump", _Alignof(struct ciuki_task_dump), 4u},
    {"offsetof.ciuki_task_dump.version", __builtin_offsetof(struct ciuki_task_dump, version), 0u},
    {"offsetof.ciuki_task_dump.size", __builtin_offsetof(struct ciuki_task_dump, size), 4u},
    {"offsetof.ciuki_task_dump.flags", __builtin_offsetof(struct ciuki_task_dump, flags), 8u},
    {"offsetof.ciuki_task_dump.buffer", __builtin_offsetof(struct ciuki_task_dump, buffer), 12u},
    {"offsetof.ciuki_task_dump.bytes", __builtin_offsetof(struct ciuki_task_dump, bytes), 16u},
    {"offsetof.ciuki_task_dump.total", __builtin_offsetof(struct ciuki_task_dump, total), 20u},
    {"offsetof.ciuki_task_dump.tasks", __builtin_offsetof(struct ciuki_task_dump, tasks), 24u},
    {"offsetof.ciuki_task_dump.blocked", __builtin_offsetof(struct ciuki_task_dump, blocked), 28u},
    {"offsetof.ciuki_task_dump.hung", __builtin_offsetof(struct ciuki_task_dump, hung), 32u},
    {"offsetof.ciuki_task_dump.stalls", __builtin_offsetof(struct ciuki_task_dump, stalls), 36u},
    {"offsetof.ciuki_task_dump.reserved", __builtin_offsetof(struct ciuki_task_dump, reserved), 40u},
    {"sizeof.ciuki_scandisk", sizeof(struct ciuki_scandisk), 200u},
    {"alignof.ciuki_scandisk", _Alignof(struct ciuki_scandisk), 4u},
    {"offsetof.ciuki_scandisk.version", __builtin_offsetof(struct ciuki_scandisk, version), 0u},
    {"offsetof.ciuki_scandisk.size", __builtin_offsetof(struct ciuki_scandisk, size), 4u},
    {"offsetof.ciuki_scandisk.drive", __builtin_offsetof(struct ciuki_scandisk, drive), 8u},
    {"offsetof.ciuki_scandisk.flags", __builtin_offsetof(struct ciuki_scandisk, flags), 12u},
    {"offsetof.ciuki_scandisk.result", __builtin_offsetof(struct ciuki_scandisk, result), 16u},
    {"offsetof.ciuki_scandisk.fat_type", __builtin_offsetof(struct ciuki_scandisk, fat_type), 20u},
    {"offsetof.ciuki_scandisk.cluster_bytes", __builtin_offsetof(struct ciuki_scandisk, cluster_bytes), 24u},
    {"offsetof.ciuki_scandisk.clusters", __builtin_offsetof(struct ciuki_scandisk, clusters), 28u},
    {"offsetof.ciuki_scandisk.free_clusters", __builtin_offsetof(struct ciuki_scandisk, free_clusters), 32u},
    {"offsetof.ciuki_scandisk.bad_clusters", __builtin_offsetof(struct ciuki_scandisk, bad_clusters), 36u},
    {"offsetof.ciuki_scandisk.directories", __builtin_offsetof(struct ciuki_scandisk, directories), 40u},
    {"offsetof.ciuki_scandisk.files", __builtin_offsetof(struct ciuki_scandisk, files), 44u},
    {"offsetof.ciuki_scandisk.directory_clusters", __builtin_offsetof(struct ciuki_scandisk, directory_clusters), 48u},
    {"offsetof.ciuki_scandisk.file_clusters", __builtin_offsetof(struct ciuki_scandisk, file_clusters), 52u},
    {"offsetof.ciuki_scandisk.lost_chains", __builtin_offsetof(struct ciuki_scandisk, lost_chains), 56u},
    {"offsetof.ciuki_scandisk.lost_clusters", __builtin_offsetof(struct ciuki_scandisk, lost_clusters), 60u},
    {"offsetof.ciuki_scandisk.salvaged_files", __builtin_offsetof(struct ciuki_scandisk, salvaged_files), 64u},
    {"offsetof.ciuki_scandisk.crosslinked_files", __builtin_offsetof(struct ciuki_scandisk, crosslinked_files), 68u},
    {"offsetof.ciuki_scandisk.crosslinks_fixed", __builtin_offsetof(struct ciuki_scandisk, crosslinks_fixed), 72u},
    {"offsetof.ciuki_scandisk.invalid_chains", __builtin_offsetof(struct ciuki_scandisk, invalid_chains), 76u},
    {"offsetof.ciuki_scandisk.size_mismatches", __builtin_offsetof(struct ciuki_scandisk, size_mismatches), 80u},
    {"offsetof.ciuki_scandisk.invalid_entries", __builtin_offsetof(struct ciuki_scandisk, invalid_entries), 84u},
    {"offsetof.ciuki_scandisk.fat_mismatches", __builtin_offsetof(struct ciuki_scandisk, fat_mismatches), 88u},
    {"offsetof.ciuki_scandisk.excess_tails", __builtin_offsetof(struct ciuki_scandisk, excess_tails), 92u},
    {"offsetof.ciuki_scandisk.surface_sectors", __builtin_offsetof(struct ciuki_scandisk, surface_sectors), 96u},
    {"offsetof.ciuki_scandisk.bad_sectors", __builtin_offsetof(struct ciuki_scandisk, bad_sectors), 100u},
    {"offsetof.ciuki_scandisk.bad_marked", __builtin_offsetof(struct ciuki_scandisk, bad_marked), 104u},
    {"offsetof.ciuki_scandisk.relocated", __builtin_offsetof(struct ciuki_scandisk, relocated), 108u},
    {"offsetof.ciuki_scandisk.unreadable_system", __builtin_offsetof(struct ciuki_scandisk, unreadable_system), 112u},
    {"offsetof.ciuki_scandisk.elapsed_ms", __builtin_offsetof(struct ciuki_scandisk, elapsed_ms), 116u},
    {"offsetof.ciuki_scandisk.found", __builtin_offsetof(struct ciuki_scandisk, found), 120u},
    {"offsetof.ciuki_scandisk.first_problem", __builtin_offsetof(struct ciuki_scandisk, first_problem), 136u},
    {"constant.CIUKI_RECOVERY_COMPONENT", CIUKI_RECOVERY_COMPONENT, 12u},
    /* fx-ota: update packages. */
    {"constant.CIUKI_RECOVERY_UPDATE", CIUKI_RECOVERY_UPDATE, 13u},
    {"constant.CIUKI_UPDATE_VERSION", CIUKI_UPDATE_VERSION, 2u},
    {"constant.CIUKI_UPDATE_STATUS", CIUKI_UPDATE_STATUS, 0u},
    {"constant.CIUKI_UPDATE_STAGE", CIUKI_UPDATE_STAGE, 1u},
    {"constant.CIUKI_UPDATE_CONFIRM", CIUKI_UPDATE_CONFIRM, 2u},
    {"constant.CIUKI_UPDATE_CANCEL", CIUKI_UPDATE_CANCEL, 3u},
    {"constant.CIUKI_UPDATE_ROLLBACK", CIUKI_UPDATE_ROLLBACK, 4u},
    {"constant.CIUKI_UPDATE_RETRY", CIUKI_UPDATE_RETRY, 5u},
    {"constant.CIUKI_UPDATE_PHASE_IDLE", CIUKI_UPDATE_PHASE_IDLE, 0u},
    {"constant.CIUKI_UPDATE_PHASE_VERIFY", CIUKI_UPDATE_PHASE_VERIFY, 1u},
    {"constant.CIUKI_UPDATE_PHASE_COPY", CIUKI_UPDATE_PHASE_COPY, 2u},
    {"constant.CIUKI_UPDATE_PHASE_FINALIZE", CIUKI_UPDATE_PHASE_FINALIZE, 3u},
    {"constant.CIUKI_UPDATE_PHASE_PENDING", CIUKI_UPDATE_PHASE_PENDING, 4u},
    {"constant.CIUKI_UPDATE_PHASE_DONE", CIUKI_UPDATE_PHASE_DONE, 5u},
    {"constant.CIUKI_UPDATE_PHASE_FAILED", CIUKI_UPDATE_PHASE_FAILED, 6u},
    {"constant.CIUKI_UPDATE_FLAG_LIVE", CIUKI_UPDATE_FLAG_LIVE, 16u},
    {"constant.CIUKI_UPDATE_FLAG_RESTART", CIUKI_UPDATE_FLAG_RESTART, 32u},
    {"constant.CIUKI_UPDATE_FLAG_BUSY", CIUKI_UPDATE_FLAG_BUSY, 64u},
    {"constant.CIUKI_UPDATE_STATE_NONE", CIUKI_UPDATE_STATE_NONE, 0u},
    {"constant.CIUKI_UPDATE_STATE_ARMED", CIUKI_UPDATE_STATE_ARMED, 1u},
    {"constant.CIUKI_UPDATE_STATE_FALLBACK", CIUKI_UPDATE_STATE_FALLBACK, 2u},
    {"constant.CIUKI_UPDATE_FLAG_PENDING", CIUKI_UPDATE_FLAG_PENDING, 1u},
    {"constant.CIUKI_UPDATE_FLAG_ROLLBACK_SET", CIUKI_UPDATE_FLAG_ROLLBACK_SET, 2u},
    {"constant.CIUKI_UPDATE_FLAG_TRIAL", CIUKI_UPDATE_FLAG_TRIAL, 4u},
    {"constant.CIUKI_UPDATE_FLAG_HELD", CIUKI_UPDATE_FLAG_HELD, 8u},
    {"constant.ESTALE", ESTALE, 116u},
    {"sizeof.ciuki_update_job", sizeof(struct ciuki_update_job), 1172u},
    {"alignof.ciuki_update_job", _Alignof(struct ciuki_update_job), 4u},
    {"offsetof.ciuki_update_job.version", __builtin_offsetof(struct ciuki_update_job, version), 0u},
    {"offsetof.ciuki_update_job.size", __builtin_offsetof(struct ciuki_update_job, size), 4u},
    {"offsetof.ciuki_update_job.action", __builtin_offsetof(struct ciuki_update_job, action), 8u},
    {"offsetof.ciuki_update_job.flags", __builtin_offsetof(struct ciuki_update_job, flags), 12u},
    {"offsetof.ciuki_update_job.path", __builtin_offsetof(struct ciuki_update_job, path), 16u},
    {"offsetof.ciuki_update_job.identity", __builtin_offsetof(struct ciuki_update_job, identity), 272u},
    {"offsetof.ciuki_update_job.base", __builtin_offsetof(struct ciuki_update_job, base), 340u},
    {"offsetof.ciuki_update_job.target", __builtin_offsetof(struct ciuki_update_job, target), 408u},
    {"offsetof.ciuki_update_job.pending_version", __builtin_offsetof(struct ciuki_update_job, pending_version), 476u},
    {"offsetof.ciuki_update_job.state", __builtin_offsetof(struct ciuki_update_job, state), 524u},
    {"offsetof.ciuki_update_job.fails", __builtin_offsetof(struct ciuki_update_job, fails), 528u},
    {"offsetof.ciuki_update_job.limit", __builtin_offsetof(struct ciuki_update_job, limit), 532u},
    {"offsetof.ciuki_update_job.generation", __builtin_offsetof(struct ciuki_update_job, generation), 536u},
    {"offsetof.ciuki_update_job.pending_files", __builtin_offsetof(struct ciuki_update_job, pending_files), 540u},
    {"offsetof.ciuki_update_job.reason", __builtin_offsetof(struct ciuki_update_job, reason), 544u},
    {"offsetof.ciuki_update_job.sequence", __builtin_offsetof(struct ciuki_update_job, sequence), 640u},
    {"offsetof.ciuki_update_job.phase", __builtin_offsetof(struct ciuki_update_job, phase), 644u},
    {"offsetof.ciuki_update_job.progress", __builtin_offsetof(struct ciuki_update_job, progress), 648u},
    {"offsetof.ciuki_update_job.restart_files", __builtin_offsetof(struct ciuki_update_job, restart_files), 652u},
    {"offsetof.ciuki_update_job.title", __builtin_offsetof(struct ciuki_update_job, title), 656u},
    {"offsetof.ciuki_update_job.components", __builtin_offsetof(struct ciuki_update_job, components), 720u},
    {"offsetof.ciuki_update_job.in_use", __builtin_offsetof(struct ciuki_update_job, in_use), 912u},
    {"offsetof.ciuki_update_job.error", __builtin_offsetof(struct ciuki_update_job, error), 1168u},

    {"constant.CIUKI_SYSTEM_SETTING_TRIAL", CIUKI_SYSTEM_SETTING_TRIAL, 10u},
    {"constant.CIUKI_SYSTEM_SETTING_DISPLAY3D", CIUKI_SYSTEM_SETTING_DISPLAY3D, 11u},
    {"constant.CIUKI_SYSTEM_SETTING_WATCHDOG", CIUKI_SYSTEM_SETTING_WATCHDOG, 12u},
    {"constant.CIUKI_SYSTEM_SETTING_PCCARD", CIUKI_SYSTEM_SETTING_PCCARD, 13u},
    {"constant.CIUKI_SYSTEM_SETTING_UPDATES", CIUKI_SYSTEM_SETTING_UPDATES, 14u},
    /* fx-updatedist: the download cache. */
    {"constant.CIUKI_RECOVERY_UPDATE_CACHE", CIUKI_RECOVERY_UPDATE_CACHE, 18u},
    {"constant.CIUKI_UPDATE_CACHE_VERSION", CIUKI_UPDATE_CACHE_VERSION, 1u},
    {"constant.CIUKI_UPDATE_CACHE_INFO", CIUKI_UPDATE_CACHE_INFO, 0u},
    {"constant.CIUKI_UPDATE_CACHE_FEED", CIUKI_UPDATE_CACHE_FEED, 1u},
    {"constant.CIUKI_UPDATE_CACHE_BEGIN", CIUKI_UPDATE_CACHE_BEGIN, 2u},
    {"constant.CIUKI_UPDATE_CACHE_WRITE", CIUKI_UPDATE_CACHE_WRITE, 3u},
    {"constant.CIUKI_UPDATE_CACHE_CLEAR", CIUKI_UPDATE_CACHE_CLEAR, 4u},
    {"constant.CIUKI_UPDATE_CACHE_STAGE", CIUKI_UPDATE_CACHE_STAGE, 5u},
    {"constant.CIUKI_UPDATE_CACHE_REPAIR", CIUKI_UPDATE_CACHE_REPAIR, 6u},
    {"constant.CIUKI_UPDATE_CACHE_RESET", CIUKI_UPDATE_CACHE_RESET, 7u},
    {"constant.CIUKI_UPDATE_CACHE_READ", CIUKI_UPDATE_CACHE_READ, 8u},
    {"constant.CIUKI_UPDATE_CACHE_SELECTED", CIUKI_UPDATE_CACHE_SELECTED, 1u},
    {"constant.CIUKI_UPDATE_CACHE_COMPLETE", CIUKI_UPDATE_CACHE_COMPLETE, 2u},
    {"constant.CIUKI_UPDATE_CACHE_DAMAGED", CIUKI_UPDATE_CACHE_DAMAGED, 4u},
    {"constant.CIUKI_UPDATE_CACHE_FLOOR_UNKNOWN", CIUKI_UPDATE_CACHE_FLOOR_UNKNOWN, 8u},
    {"constant.CIUKI_UPDATE_CACHE_DATA_MAX", CIUKI_UPDATE_CACHE_DATA_MAX, 32768u},
    {"constant.CIUKI_UPDATE_CACHE_FEED_MAX", CIUKI_UPDATE_CACHE_FEED_MAX, 65536u},
    {"constant.CIUKI_UPDATE_CACHE_SIGNATURE_MAX", CIUKI_UPDATE_CACHE_SIGNATURE_MAX, 80u},
    {"sizeof.ciuki_update_cache", sizeof(struct ciuki_update_cache), 388u},
    {"alignof.ciuki_update_cache", _Alignof(struct ciuki_update_cache), 4u},
    {"offsetof.ciuki_update_cache.version", __builtin_offsetof(struct ciuki_update_cache, version), 0u},
    {"offsetof.ciuki_update_cache.size", __builtin_offsetof(struct ciuki_update_cache, size), 4u},
    {"offsetof.ciuki_update_cache.action", __builtin_offsetof(struct ciuki_update_cache, action), 8u},
    {"offsetof.ciuki_update_cache.flags", __builtin_offsetof(struct ciuki_update_cache, flags), 12u},
    {"offsetof.ciuki_update_cache.data", __builtin_offsetof(struct ciuki_update_cache, data), 16u},
    {"offsetof.ciuki_update_cache.length", __builtin_offsetof(struct ciuki_update_cache, length), 20u},
    {"offsetof.ciuki_update_cache.offset", __builtin_offsetof(struct ciuki_update_cache, offset), 24u},
    {"offsetof.ciuki_update_cache.total", __builtin_offsetof(struct ciuki_update_cache, total), 28u},
    {"offsetof.ciuki_update_cache.held", __builtin_offsetof(struct ciuki_update_cache, held), 32u},
    {"offsetof.ciuki_update_cache.sequence", __builtin_offsetof(struct ciuki_update_cache, sequence), 36u},
    {"offsetof.ciuki_update_cache.signature_bytes", __builtin_offsetof(struct ciuki_update_cache, signature_bytes), 40u},
    {"offsetof.ciuki_update_cache.error", __builtin_offsetof(struct ciuki_update_cache, error), 44u},
    {"offsetof.ciuki_update_cache.signature", __builtin_offsetof(struct ciuki_update_cache, signature), 48u},
    {"offsetof.ciuki_update_cache.sha256", __builtin_offsetof(struct ciuki_update_cache, sha256), 128u},
    {"offsetof.ciuki_update_cache.name", __builtin_offsetof(struct ciuki_update_cache, name), 196u},
    {"offsetof.ciuki_update_cache.channel", __builtin_offsetof(struct ciuki_update_cache, channel), 260u},
    {"offsetof.ciuki_update_cache.reason", __builtin_offsetof(struct ciuki_update_cache, reason), 292u},
    {"constant.CIUKI_COMPONENT_VERSION", CIUKI_COMPONENT_VERSION, 1u},
    {"constant.CIUKI_COMPONENT_REMOVE", CIUKI_COMPONENT_REMOVE, 0u},
    {"constant.CIUKI_COMPONENT_ADD", CIUKI_COMPONENT_ADD, 1u},
    {"sizeof.ciuki_component_job", sizeof(struct ciuki_component_job), 564u},
    {"alignof.ciuki_component_job", _Alignof(struct ciuki_component_job), 4u},
    {"offsetof.ciuki_component_job.version", __builtin_offsetof(struct ciuki_component_job, version), 0u},
    {"offsetof.ciuki_component_job.size", __builtin_offsetof(struct ciuki_component_job, size), 4u},
    {"offsetof.ciuki_component_job.action", __builtin_offsetof(struct ciuki_component_job, action), 8u},
    {"offsetof.ciuki_component_job.reserved", __builtin_offsetof(struct ciuki_component_job, reserved), 12u},
    {"offsetof.ciuki_component_job.component", __builtin_offsetof(struct ciuki_component_job, component), 16u},
    {"offsetof.ciuki_component_job.path", __builtin_offsetof(struct ciuki_component_job, path), 48u},
    {"offsetof.ciuki_component_job.source", __builtin_offsetof(struct ciuki_component_job, source), 308u},
    /* sec-sysvc: SYSTEM services of call 99 (boot configuration, logs, driver packs). */
    {"constant.CIUKI_RECOVERY_BOOT_CONFIG", CIUKI_RECOVERY_BOOT_CONFIG, 5u},
    {"constant.CIUKI_RECOVERY_LOG", CIUKI_RECOVERY_LOG, 6u},
    {"constant.CIUKI_RECOVERY_DRIVER_PACK", CIUKI_RECOVERY_DRIVER_PACK, 7u},
    {"constant.CIUKI_RECOVERY_SFC_RESTORE", CIUKI_RECOVERY_SFC_RESTORE, 8u},
    {"constant.CIUKI_SFC_RESTORE_VERSION", CIUKI_SFC_RESTORE_VERSION, 1u},
    {"constant.CIUKI_BOOT_CONFIG_VERSION", CIUKI_BOOT_CONFIG_VERSION, 1u},
    {"constant.CIUKI_BOOT_CONFIG_SET", CIUKI_BOOT_CONFIG_SET, 1u},
    {"constant.CIUKI_BOOT_CONFIG_MAX", CIUKI_BOOT_CONFIG_MAX, 127u},
    {"constant.CIUKI_SYSTEM_LOG_VERSION", CIUKI_SYSTEM_LOG_VERSION, 1u},
    {"constant.CIUKI_SYSTEM_LOG_LIST", CIUKI_SYSTEM_LOG_LIST, 1u},
    {"constant.CIUKI_SYSTEM_LOG_READ", CIUKI_SYSTEM_LOG_READ, 2u},
    {"constant.CIUKI_SYSTEM_LOG_APPEND", CIUKI_SYSTEM_LOG_APPEND, 3u},
    {"constant.CIUKI_SYSTEM_LOG_REPLACE", CIUKI_SYSTEM_LOG_REPLACE, 4u},
    {"constant.CIUKI_SYSTEM_LOG_MACHINE", CIUKI_SYSTEM_LOG_MACHINE, 1u},
    {"constant.CIUKI_SYSTEM_LOG_USER", CIUKI_SYSTEM_LOG_USER, 2u},
    {"constant.CIUKI_SYSTEM_LOG_NAME_MAX", CIUKI_SYSTEM_LOG_NAME_MAX, 48u},
    {"constant.CIUKI_SYSTEM_LOG_DATA_MAX", CIUKI_SYSTEM_LOG_DATA_MAX, 65536u},
    {"constant.CIUKI_SYSTEM_LOG_LIMIT", CIUKI_SYSTEM_LOG_LIMIT, 65536u},
    {"constant.CIUKI_SYSTEM_LOG_LIMIT_MAX", CIUKI_SYSTEM_LOG_LIMIT_MAX, 1048576u},
    {"constant.CIUKI_DRIVER_PACK_JOB_VERSION", CIUKI_DRIVER_PACK_JOB_VERSION, 1u},
    {"constant.CIUKI_DRIVER_PACK_INSTALL", CIUKI_DRIVER_PACK_INSTALL, 1u},
    {"constant.CIUKI_DRIVER_PACK_REMOVE", CIUKI_DRIVER_PACK_REMOVE, 2u},
    {"constant.CIUKI_DRIVER_PACK_MANIFEST_BYTES", CIUKI_DRIVER_PACK_MANIFEST_BYTES, 4194304u}, /* NDP v8 maximum, fx-ndis round 14 */
    {"constant.CIUKI_DRIVER_PACK_SOURCE_BYTES", CIUKI_DRIVER_PACK_SOURCE_BYTES, 192u},
    {"constant.CIUKI_DRIVER_PACK_FILES", CIUKI_DRIVER_PACK_FILES, 32u},
    {"sizeof.ciuki_boot_config", sizeof(struct ciuki_boot_config), 144u},
    {"alignof.ciuki_boot_config", _Alignof(struct ciuki_boot_config), 4u},
    {"offsetof.ciuki_boot_config.version", __builtin_offsetof(struct ciuki_boot_config, version), 0u},
    {"offsetof.ciuki_boot_config.size", __builtin_offsetof(struct ciuki_boot_config, size), 4u},
    {"offsetof.ciuki_boot_config.action", __builtin_offsetof(struct ciuki_boot_config, action), 8u},
    {"offsetof.ciuki_boot_config.length", __builtin_offsetof(struct ciuki_boot_config, length), 12u},
    {"offsetof.ciuki_boot_config.text", __builtin_offsetof(struct ciuki_boot_config, text), 16u},
    {"sizeof.ciuki_system_log", sizeof(struct ciuki_system_log), 96u},
    {"alignof.ciuki_system_log", _Alignof(struct ciuki_system_log), 4u},
    {"offsetof.ciuki_system_log.version", __builtin_offsetof(struct ciuki_system_log, version), 0u},
    {"offsetof.ciuki_system_log.size", __builtin_offsetof(struct ciuki_system_log, size), 4u},
    {"offsetof.ciuki_system_log.action", __builtin_offsetof(struct ciuki_system_log, action), 8u},
    {"offsetof.ciuki_system_log.scope", __builtin_offsetof(struct ciuki_system_log, scope), 12u},
    {"offsetof.ciuki_system_log.index", __builtin_offsetof(struct ciuki_system_log, index), 16u},
    {"offsetof.ciuki_system_log.offset", __builtin_offsetof(struct ciuki_system_log, offset), 20u},
    {"offsetof.ciuki_system_log.buffer", __builtin_offsetof(struct ciuki_system_log, buffer), 24u},
    {"offsetof.ciuki_system_log.bytes", __builtin_offsetof(struct ciuki_system_log, bytes), 28u},
    {"offsetof.ciuki_system_log.total", __builtin_offsetof(struct ciuki_system_log, total), 32u},
    {"offsetof.ciuki_system_log.limit", __builtin_offsetof(struct ciuki_system_log, limit), 36u},
    {"offsetof.ciuki_system_log.reserved", __builtin_offsetof(struct ciuki_system_log, reserved), 40u},
    {"offsetof.ciuki_system_log.name", __builtin_offsetof(struct ciuki_system_log, name), 48u},
    {"sizeof.ciuki_driver_pack_job", sizeof(struct ciuki_driver_pack_job), 480u},
    {"alignof.ciuki_driver_pack_job", _Alignof(struct ciuki_driver_pack_job), 4u},
    {"offsetof.ciuki_driver_pack_job.version", __builtin_offsetof(struct ciuki_driver_pack_job, version), 0u},
    {"offsetof.ciuki_driver_pack_job.size", __builtin_offsetof(struct ciuki_driver_pack_job, size), 4u},
    {"offsetof.ciuki_driver_pack_job.action", __builtin_offsetof(struct ciuki_driver_pack_job, action), 8u},
    {"offsetof.ciuki_driver_pack_job.manifest", __builtin_offsetof(struct ciuki_driver_pack_job, manifest), 12u},
    {"offsetof.ciuki_driver_pack_job.manifest_bytes", __builtin_offsetof(struct ciuki_driver_pack_job, manifest_bytes), 16u},
    {"offsetof.ciuki_driver_pack_job.sources", __builtin_offsetof(struct ciuki_driver_pack_job, sources), 20u},
    {"offsetof.ciuki_driver_pack_job.source_bytes", __builtin_offsetof(struct ciuki_driver_pack_job, source_bytes), 24u},
    {"offsetof.ciuki_driver_pack_job.reserved", __builtin_offsetof(struct ciuki_driver_pack_job, reserved), 28u},
    {"offsetof.ciuki_driver_pack_job.bus", __builtin_offsetof(struct ciuki_driver_pack_job, bus), 32u},
    {"offsetof.ciuki_driver_pack_job.slot", __builtin_offsetof(struct ciuki_driver_pack_job, slot), 36u},
    {"offsetof.ciuki_driver_pack_job.function", __builtin_offsetof(struct ciuki_driver_pack_job, function), 40u},
    {"offsetof.ciuki_driver_pack_job.vendor", __builtin_offsetof(struct ciuki_driver_pack_job, vendor), 44u},
    {"offsetof.ciuki_driver_pack_job.device", __builtin_offsetof(struct ciuki_driver_pack_job, device), 48u},
    {"offsetof.ciuki_driver_pack_job.sub_vendor", __builtin_offsetof(struct ciuki_driver_pack_job, sub_vendor), 52u},
    {"offsetof.ciuki_driver_pack_job.sub_device", __builtin_offsetof(struct ciuki_driver_pack_job, sub_device), 56u},
    {"offsetof.ciuki_driver_pack_job.revision", __builtin_offsetof(struct ciuki_driver_pack_job, revision), 60u},
    {"offsetof.ciuki_driver_pack_job.root", __builtin_offsetof(struct ciuki_driver_pack_job, root), 64u},
    {"offsetof.ciuki_driver_pack_job.reason", __builtin_offsetof(struct ciuki_driver_pack_job, reason), 320u},
    {"sizeof.ciuki_sfc_restore", sizeof(struct ciuki_sfc_restore), 432u},
    {"alignof.ciuki_sfc_restore", _Alignof(struct ciuki_sfc_restore), 4u},
    {"offsetof.ciuki_sfc_restore.version", __builtin_offsetof(struct ciuki_sfc_restore, version), 0u},
    {"offsetof.ciuki_sfc_restore.size", __builtin_offsetof(struct ciuki_sfc_restore, size), 4u},
    {"offsetof.ciuki_sfc_restore.reserved", __builtin_offsetof(struct ciuki_sfc_restore, reserved), 8u},
    {"offsetof.ciuki_sfc_restore.path", __builtin_offsetof(struct ciuki_sfc_restore, path), 16u},
    {"offsetof.ciuki_sfc_restore.source", __builtin_offsetof(struct ciuki_sfc_restore, source), 176u},
    /* sec-sysvc2: SYSTEM jobs and sealed boot settings of call 99. */
    {"constant.CIUKI_RECOVERY_JOB", CIUKI_RECOVERY_JOB, 9u},
    {"constant.CIUKI_RECOVERY_SETTING", CIUKI_RECOVERY_SETTING, 10u},
    {"constant.CIUKI_SYSTEM_JOB_VERSION", CIUKI_SYSTEM_JOB_VERSION, 1u},
    {"constant.CIUKI_SYSTEM_JOB_STARTUP_REPORT", CIUKI_SYSTEM_JOB_STARTUP_REPORT, 1u},
    {"constant.CIUKI_SYSTEM_SETTING_VERSION", CIUKI_SYSTEM_SETTING_VERSION, 1u},
    {"constant.CIUKI_SYSTEM_SETTING_SET", CIUKI_SYSTEM_SETTING_SET, 1u},
    {"constant.CIUKI_SYSTEM_SETTING_HWPROFILES", CIUKI_SYSTEM_SETTING_HWPROFILES, 1u},
    {"constant.CIUKI_SYSTEM_SETTING_PERFORMANCE", CIUKI_SYSTEM_SETTING_PERFORMANCE, 2u},
    {"constant.CIUKI_SYSTEM_SETTING_ACCEL_RETRY", CIUKI_SYSTEM_SETTING_ACCEL_RETRY, 3u},
    {"constant.CIUKI_SYSTEM_SETTING_MAX", CIUKI_SYSTEM_SETTING_MAX, 24575u},
    /* sec-k08: sealed clock.cfg (S2-5) and machine power buttons (U4-6). */
    {"constant.CIUKI_SYSTEM_SETTING_CLOCK", CIUKI_SYSTEM_SETTING_CLOCK, 4u},
    {"constant.CIUKI_SYSTEM_SETTING_POWER", CIUKI_SYSTEM_SETTING_POWER, 5u},
    {"sizeof.ciuki_system_job", sizeof(struct ciuki_system_job), 32u},
    {"alignof.ciuki_system_job", _Alignof(struct ciuki_system_job), 4u},
    {"offsetof.ciuki_system_job.version", __builtin_offsetof(struct ciuki_system_job, version), 0u},
    {"offsetof.ciuki_system_job.size", __builtin_offsetof(struct ciuki_system_job, size), 4u},
    {"offsetof.ciuki_system_job.job", __builtin_offsetof(struct ciuki_system_job, job), 8u},
    {"offsetof.ciuki_system_job.done", __builtin_offsetof(struct ciuki_system_job, done), 12u},
    {"offsetof.ciuki_system_job.reserved", __builtin_offsetof(struct ciuki_system_job, reserved), 16u},
    {"sizeof.ciuki_system_setting", sizeof(struct ciuki_system_setting), 32u},
    {"alignof.ciuki_system_setting", _Alignof(struct ciuki_system_setting), 4u},
    {"offsetof.ciuki_system_setting.version", __builtin_offsetof(struct ciuki_system_setting, version), 0u},
    {"offsetof.ciuki_system_setting.size", __builtin_offsetof(struct ciuki_system_setting, size), 4u},
    {"offsetof.ciuki_system_setting.action", __builtin_offsetof(struct ciuki_system_setting, action), 8u},
    {"offsetof.ciuki_system_setting.setting", __builtin_offsetof(struct ciuki_system_setting, setting), 12u},
    {"offsetof.ciuki_system_setting.buffer", __builtin_offsetof(struct ciuki_system_setting, buffer), 16u},
    {"offsetof.ciuki_system_setting.length", __builtin_offsetof(struct ciuki_system_setting, length), 20u},
    {"offsetof.ciuki_system_setting.reserved", __builtin_offsetof(struct ciuki_system_setting, reserved), 24u},
    {"sizeof.ciuki_file_info", sizeof(struct ciuki_file_info), 88u},
    {"alignof.ciuki_file_info", _Alignof(struct ciuki_file_info), 4u},
    {"offsetof.ciuki_file_info.version", __builtin_offsetof(struct ciuki_file_info, version), 0u},
    {"offsetof.ciuki_file_info.size", __builtin_offsetof(struct ciuki_file_info, size), 4u},
    {"offsetof.ciuki_file_info.operation", __builtin_offsetof(struct ciuki_file_info, operation), 8u},
    {"offsetof.ciuki_file_info.mask", __builtin_offsetof(struct ciuki_file_info, mask), 12u},
    {"offsetof.ciuki_file_info.attributes", __builtin_offsetof(struct ciuki_file_info, attributes), 16u},
    {"offsetof.ciuki_file_info.flags", __builtin_offsetof(struct ciuki_file_info, flags), 20u},
    {"offsetof.ciuki_file_info.file_size", __builtin_offsetof(struct ciuki_file_info, file_size), 24u},
    {"offsetof.ciuki_file_info.allocated", __builtin_offsetof(struct ciuki_file_info, allocated), 32u},
    {"offsetof.ciuki_file_info.created", __builtin_offsetof(struct ciuki_file_info, created), 40u},
    {"offsetof.ciuki_file_info.accessed", __builtin_offsetof(struct ciuki_file_info, accessed), 48u},
    {"offsetof.ciuki_file_info.modified", __builtin_offsetof(struct ciuki_file_info, modified), 56u},
    {"offsetof.ciuki_file_info.created_ms", __builtin_offsetof(struct ciuki_file_info, created_ms), 64u},
    {"offsetof.ciuki_file_info.reserved", __builtin_offsetof(struct ciuki_file_info, reserved), 68u},
    {"offsetof.ciuki_file_info.short_name", __builtin_offsetof(struct ciuki_file_info, short_name), 72u},
    {"sizeof.ciuki_media_label", sizeof(struct ciuki_media_label), 160u},
    {"alignof.ciuki_media_label", _Alignof(struct ciuki_media_label), 4u},
    {"offsetof.ciuki_media_label.version", __builtin_offsetof(struct ciuki_media_label, version), 0u},
    {"offsetof.ciuki_media_label.size", __builtin_offsetof(struct ciuki_media_label, size), 4u},
    {"offsetof.ciuki_media_label.drive", __builtin_offsetof(struct ciuki_media_label, drive), 8u},
    {"offsetof.ciuki_media_label.flags", __builtin_offsetof(struct ciuki_media_label, flags), 12u},
    {"offsetof.ciuki_media_label.label", __builtin_offsetof(struct ciuki_media_label, label), 16u},
    {"offsetof.ciuki_media_label.serial", __builtin_offsetof(struct ciuki_media_label, serial), 28u},
    {"offsetof.ciuki_media_label.long_label", __builtin_offsetof(struct ciuki_media_label, long_label), 32u},
    {"offsetof.ciuki_dirent.d_attributes", __builtin_offsetof(struct ciuki_dirent, d_attributes), 21u},
    {"constant.CIUKI_HARDWARE_VERSION", CIUKI_HARDWARE_VERSION, 3u},
    {"sizeof.ciuki_hardware_info", sizeof(struct ciuki_hardware_info), 4500u},
    {"alignof.ciuki_hardware_info", _Alignof(struct ciuki_hardware_info), 4u},
    {"offsetof.ciuki_hardware_info.version", __builtin_offsetof(struct ciuki_hardware_info, version), 0u},
    {"offsetof.ciuki_hardware_info.size", __builtin_offsetof(struct ciuki_hardware_info, size), 4u},
    {"offsetof.ciuki_hardware_info.memmap_source", __builtin_offsetof(struct ciuki_hardware_info, memmap_source), 8u},
    {"offsetof.ciuki_hardware_info.memmap_count", __builtin_offsetof(struct ciuki_hardware_info, memmap_count), 12u},
    {"offsetof.ciuki_hardware_info.cpuid_ecx", __builtin_offsetof(struct ciuki_hardware_info, cpuid_ecx), 16u},
    {"offsetof.ciuki_hardware_info.cpuid_edx", __builtin_offsetof(struct ciuki_hardware_info, cpuid_edx), 20u},
    {"offsetof.ciuki_hardware_info.smbios_valid", __builtin_offsetof(struct ciuki_hardware_info, smbios_valid), 24u},
    {"offsetof.ciuki_hardware_info.memory_bytes", __builtin_offsetof(struct ciuki_hardware_info, memory_bytes), 28u},
    {"offsetof.ciuki_hardware_info.vendor", __builtin_offsetof(struct ciuki_hardware_info, vendor), 76u},
    {"offsetof.ciuki_hardware_info.product", __builtin_offsetof(struct ciuki_hardware_info, product), 124u},
    {"offsetof.ciuki_hardware_info.bios_vendor", __builtin_offsetof(struct ciuki_hardware_info, bios_vendor), 172u},
    {"offsetof.ciuki_hardware_info.bios_version", __builtin_offsetof(struct ciuki_hardware_info, bios_version), 220u},
    {"offsetof.ciuki_hardware_info.bios_date", __builtin_offsetof(struct ciuki_hardware_info, bios_date), 268u},
    {"offsetof.ciuki_hardware_info.build_id", __builtin_offsetof(struct ciuki_hardware_info, build_id), 316u},
    {"offsetof.ciuki_hardware_info.log_active", __builtin_offsetof(struct ciuki_hardware_info, log_active), 380u},
    {"offsetof.ciuki_hardware_info.log_position", __builtin_offsetof(struct ciuki_hardware_info, log_position), 384u},
    {"offsetof.ciuki_hardware_info.log_pending_bytes", __builtin_offsetof(struct ciuki_hardware_info, log_pending_bytes), 388u},
    {"offsetof.ciuki_hardware_info.log_dropped", __builtin_offsetof(struct ciuki_hardware_info, log_dropped), 392u},
    {"offsetof.ciuki_hardware_info.log_pending", __builtin_offsetof(struct ciuki_hardware_info, log_pending), 404u},
    {"offsetof.ciuki_hardware_info.log_ring_start", __builtin_offsetof(struct ciuki_hardware_info, log_ring_start), 396u},
    {"offsetof.ciuki_hardware_info.log_limit", __builtin_offsetof(struct ciuki_hardware_info, log_limit), 400u},
    {"constant.COM_GET_OWNER", COM_GET_OWNER, 0x434f0105u},
    {"constant.COM_SET_MOUSE", COM_SET_MOUSE, 0x434f0106u},
    {"constant.COM_CLEAR_ERRORS", COM_CLEAR_ERRORS, 0x434f0107u},
    {"constant.CIUKI_COM_OWNER_NONE", CIUKI_COM_OWNER_NONE, 0x0u},
    {"constant.CIUKI_COM_OWNER_NATIVE", CIUKI_COM_OWNER_NATIVE, 0x1u},
    {"constant.CIUKI_COM_OWNER_VM", CIUKI_COM_OWNER_VM, 0x2u},
    {"constant.CIUKI_COM_OWNER_MOUSE", CIUKI_COM_OWNER_MOUSE, 0x3u},
    {"constant.CIUKI_COM_OWNER_ENUMERATOR", CIUKI_COM_OWNER_ENUMERATOR, 0x4u},
    {"constant.CIUKI_COM_OWNER_LOGGER", CIUKI_COM_OWNER_LOGGER, 0x5u},
    {"constant.CIUKI_SERIAL_MOUSE_OFF", CIUKI_SERIAL_MOUSE_OFF, 0x0u},
    {"constant.CIUKI_SERIAL_MOUSE_MICROSOFT", CIUKI_SERIAL_MOUSE_MICROSOFT, 0x1u},
    {"constant.CIUKI_SERIAL_MOUSE_LOGITECH", CIUKI_SERIAL_MOUSE_LOGITECH, 0x2u},
    {"constant.CIUKI_SERIAL_MOUSE_SYSTEMS", CIUKI_SERIAL_MOUSE_SYSTEMS, 0x3u},
    {"constant.CIUKI_SERIAL_MOUSE_WHEEL", CIUKI_SERIAL_MOUSE_WHEEL, 0x4u},
    {"sizeof.ciuki_com_owner", sizeof(struct ciuki_com_owner), 24u},
    {"alignof.ciuki_com_owner", _Alignof(struct ciuki_com_owner), 4u},
    {"offsetof.ciuki_com_owner.version", __builtin_offsetof(struct ciuki_com_owner, version), 0u},
    {"offsetof.ciuki_com_owner.size", __builtin_offsetof(struct ciuki_com_owner, size), 4u},
    {"offsetof.ciuki_com_owner.kind", __builtin_offsetof(struct ciuki_com_owner, kind), 8u},
    {"offsetof.ciuki_com_owner.id", __builtin_offsetof(struct ciuki_com_owner, id), 12u},
    {"offsetof.ciuki_com_owner.generation", __builtin_offsetof(struct ciuki_com_owner, generation), 16u},
    {"offsetof.ciuki_com_owner.reserved", __builtin_offsetof(struct ciuki_com_owner, reserved), 20u},
    {"sizeof.ciuki_com_mouse", sizeof(struct ciuki_com_mouse), 16u},
    {"alignof.ciuki_com_mouse", _Alignof(struct ciuki_com_mouse), 4u},
    {"offsetof.ciuki_com_mouse.version", __builtin_offsetof(struct ciuki_com_mouse, version), 0u},
    {"offsetof.ciuki_com_mouse.size", __builtin_offsetof(struct ciuki_com_mouse, size), 4u},
    {"offsetof.ciuki_com_mouse.protocol", __builtin_offsetof(struct ciuki_com_mouse, protocol), 8u},
    {"offsetof.ciuki_com_mouse.reserved", __builtin_offsetof(struct ciuki_com_mouse, reserved), 12u},
    {"constant.CIUKI_JOYSTICK_VERSION", CIUKI_JOYSTICK_VERSION, 1u},
    {"constant.CIUKI_GAMEPORT_FIRST", CIUKI_GAMEPORT_FIRST, 257u},
    {"constant.CIUKI_JOYSTICK_LAST", CIUKI_JOYSTICK_LAST, 264u},
    {"constant.INPUT_JOY_CONTROL", INPUT_JOY_CONTROL, 18692u},
    {"constant.CIUKI_JOY_IDENTITY_QUERY", CIUKI_JOY_IDENTITY_QUERY, 3u},
    {"constant.CIUKI_JOY_IDENTITY_VERSION", CIUKI_JOY_IDENTITY_VERSION, 1u},
    {"constant.CIUKI_JOY_IDENTITY_UNIQUE", CIUKI_JOY_IDENTITY_UNIQUE, 1u},
    {"constant.CIUKI_JOY_IDENTITY_AMBIGUOUS", CIUKI_JOY_IDENTITY_AMBIGUOUS, 2u},
    {"sizeof.ciuki_joystick_identity", sizeof(struct ciuki_joystick_identity), 56u},
    {"alignof.ciuki_joystick_identity", _Alignof(struct ciuki_joystick_identity), 4u},
    {"offsetof.ciuki_joystick_identity.version", __builtin_offsetof(struct ciuki_joystick_identity, version), 0u},
    {"offsetof.ciuki_joystick_identity.size", __builtin_offsetof(struct ciuki_joystick_identity, size), 4u},
    {"offsetof.ciuki_joystick_identity.device", __builtin_offsetof(struct ciuki_joystick_identity, device), 8u},
    {"offsetof.ciuki_joystick_identity.generation", __builtin_offsetof(struct ciuki_joystick_identity, generation), 12u},
    {"offsetof.ciuki_joystick_identity.session", __builtin_offsetof(struct ciuki_joystick_identity, session), 16u},
    {"offsetof.ciuki_joystick_identity.flags", __builtin_offsetof(struct ciuki_joystick_identity, flags), 20u},
    {"offsetof.ciuki_joystick_identity.identity", __builtin_offsetof(struct ciuki_joystick_identity, identity), 24u},
    {"constant.CIUKI_JOY_QUERY", CIUKI_JOY_QUERY, 0u},
    {"constant.CIUKI_JOY_CALIBRATE", CIUKI_JOY_CALIBRATE, 1u},
    {"constant.CIUKI_JOY_ROUTE", CIUKI_JOY_ROUTE, 2u},
    {"constant.CIUKI_JOY_CONFIGURE", CIUKI_JOY_CONFIGURE, 3u},
    {"constant.CIUKI_JOY_GET_ROUTE", CIUKI_JOY_GET_ROUTE, 4u},
    {"constant.CIUKI_JOY_NEXT", CIUKI_JOY_NEXT, 5u},
    {"constant.CIUKI_JOY_SAVE_GAME", CIUKI_JOY_SAVE_GAME, 6u},
    {"constant.CIUKI_JOY_SAVE_STATUS", CIUKI_JOY_SAVE_STATUS, 7u},
    {"constant.CIUKI_JOY_GET_GAME", CIUKI_JOY_GET_GAME, 8u},
    {"constant.CIUKI_DOSVM_PORT_FALLBACK", CIUKI_DOSVM_PORT_FALLBACK, 2u},
    {"constant.CIUKI_DOSVM_PORT_SETTINGS_INVALID", CIUKI_DOSVM_PORT_SETTINGS_INVALID, 4u},
    {"constant.CIUKI_DOSVM_JOYSTICK_FALLBACK", CIUKI_DOSVM_JOYSTICK_FALLBACK, 1u},
    {"constant.CIUKI_JOY_FOUR_AXIS", CIUKI_JOY_FOUR_AXIS, 0u},
    {"constant.CIUKI_JOY_TWO_STICKS", CIUKI_JOY_TWO_STICKS, 1u},
    {"constant.CIUKI_JOY_DISABLED", CIUKI_JOY_DISABLED, 4294967295u},
    {"offsetof.ciuki_joystick_control.session", __builtin_offsetof(struct ciuki_joystick_control, session), 96u},
    {"sizeof.ciuki_force_control",sizeof(struct ciuki_force_control),152u},
    {"alignof.ciuki_force_control",_Alignof(struct ciuki_force_control),4u},
    {"offsetof.ciuki_force_control.version",__builtin_offsetof(struct ciuki_force_control,version),0u},
    {"offsetof.ciuki_force_control.size",__builtin_offsetof(struct ciuki_force_control,size),4u},
    {"offsetof.ciuki_force_control.device",__builtin_offsetof(struct ciuki_force_control,device),8u},
    {"offsetof.ciuki_force_control.generation",__builtin_offsetof(struct ciuki_force_control,generation),12u},
    {"offsetof.ciuki_force_control.operation",__builtin_offsetof(struct ciuki_force_control,operation),16u},
    {"offsetof.ciuki_force_control.effect",__builtin_offsetof(struct ciuki_force_control,effect),20u},
    {"offsetof.ciuki_force_control.type",__builtin_offsetof(struct ciuki_force_control,type),24u},
    {"offsetof.ciuki_force_control.flags",__builtin_offsetof(struct ciuki_force_control,flags),28u},
    {"offsetof.ciuki_force_control.types",__builtin_offsetof(struct ciuki_force_control,types),32u},
    {"offsetof.ciuki_force_control.axes",__builtin_offsetof(struct ciuki_force_control,axes),36u},
    {"offsetof.ciuki_force_control.duration",__builtin_offsetof(struct ciuki_force_control,duration),40u},
    {"offsetof.ciuki_force_control.sample_period",__builtin_offsetof(struct ciuki_force_control,sample_period),44u},
    {"offsetof.ciuki_force_control.gain",__builtin_offsetof(struct ciuki_force_control,gain),48u},
    {"offsetof.ciuki_force_control.trigger",__builtin_offsetof(struct ciuki_force_control,trigger),52u},
    {"offsetof.ciuki_force_control.trigger_repeat",__builtin_offsetof(struct ciuki_force_control,trigger_repeat),56u},
    {"offsetof.ciuki_force_control.start_delay",__builtin_offsetof(struct ciuki_force_control,start_delay),60u},
    {"offsetof.ciuki_force_control.direction",__builtin_offsetof(struct ciuki_force_control,direction),64u},
    {"offsetof.ciuki_force_control.attack_level",__builtin_offsetof(struct ciuki_force_control,attack_level),72u},
    {"offsetof.ciuki_force_control.attack_time",__builtin_offsetof(struct ciuki_force_control,attack_time),76u},
    {"offsetof.ciuki_force_control.fade_level",__builtin_offsetof(struct ciuki_force_control,fade_level),80u},
    {"offsetof.ciuki_force_control.fade_time",__builtin_offsetof(struct ciuki_force_control,fade_time),84u},
    {"offsetof.ciuki_force_control.parameters",__builtin_offsetof(struct ciuki_force_control,parameters),88u},
    {"offsetof.ciuki_force_control.iterations",__builtin_offsetof(struct ciuki_force_control,iterations),136u},
    {"offsetof.ciuki_force_control.state",__builtin_offsetof(struct ciuki_force_control,state),140u},
    {"offsetof.ciuki_force_control.token",__builtin_offsetof(struct ciuki_force_control,token),144u},
    {"offsetof.ciuki_force_control.reserved",__builtin_offsetof(struct ciuki_force_control,reserved),148u},
    {"rows.ciuki_force_control.parameters",2u,2u},
    {"components.ciuki_force_control.parameters",6u,6u},
    {"strideof.ciuki_force_control.parameters",sizeof(((struct ciuki_force_control *)0)->parameters[0]),24u},
    {"constant.CIUKI_FORCE_VERSION",CIUKI_FORCE_VERSION,1u},
    {"constant.INPUT_FORCE_CONTROL",INPUT_FORCE_CONTROL,0x490au},
    {"constant.CIUKI_FORCE_QUERY",CIUKI_FORCE_QUERY,0u},
    {"constant.CIUKI_FORCE_ACQUIRE",CIUKI_FORCE_ACQUIRE,1u},
    {"constant.CIUKI_FORCE_RELEASE",CIUKI_FORCE_RELEASE,2u},
    {"constant.CIUKI_FORCE_DOWNLOAD",CIUKI_FORCE_DOWNLOAD,3u},
    {"constant.CIUKI_FORCE_START",CIUKI_FORCE_START,4u},
    {"constant.CIUKI_FORCE_STOP",CIUKI_FORCE_STOP,5u},
    {"constant.CIUKI_FORCE_UNLOAD",CIUKI_FORCE_UNLOAD,6u},
    {"constant.CIUKI_FORCE_STATUS",CIUKI_FORCE_STATUS,7u},
    {"constant.CIUKI_FORCE_COMMAND",CIUKI_FORCE_COMMAND,8u},
    {"constant.CIUKI_FORCE_STATE",CIUKI_FORCE_STATE,9u},
    {"constant.CIUKI_FORCE_GAIN",CIUKI_FORCE_GAIN,10u},
    {"sizeof.ciuki_joystick_control", sizeof(struct ciuki_joystick_control), 100u},
    {"alignof.ciuki_joystick_control", _Alignof(struct ciuki_joystick_control), 4u},
    {"offsetof.ciuki_joystick_control.version", __builtin_offsetof(struct ciuki_joystick_control, version), 0u},
    {"offsetof.ciuki_joystick_control.size", __builtin_offsetof(struct ciuki_joystick_control, size), 4u},
    {"offsetof.ciuki_joystick_control.device", __builtin_offsetof(struct ciuki_joystick_control, device), 8u},
    {"offsetof.ciuki_joystick_control.generation", __builtin_offsetof(struct ciuki_joystick_control, generation), 12u},
    {"offsetof.ciuki_joystick_control.operation", __builtin_offsetof(struct ciuki_joystick_control, operation), 16u},
    {"offsetof.ciuki_joystick_control.axis", __builtin_offsetof(struct ciuki_joystick_control, axis), 20u},
    {"offsetof.ciuki_joystick_control.minimum", __builtin_offsetof(struct ciuki_joystick_control, minimum), 24u},
    {"offsetof.ciuki_joystick_control.centre", __builtin_offsetof(struct ciuki_joystick_control, centre), 28u},
    {"offsetof.ciuki_joystick_control.maximum", __builtin_offsetof(struct ciuki_joystick_control, maximum), 32u},
    {"offsetof.ciuki_joystick_control.axes", __builtin_offsetof(struct ciuki_joystick_control, axes), 36u},
    {"offsetof.ciuki_joystick_control.buttons", __builtin_offsetof(struct ciuki_joystick_control, buttons), 40u},
    {"offsetof.ciuki_joystick_control.attached", __builtin_offsetof(struct ciuki_joystick_control, attached), 44u},
    {"offsetof.ciuki_joystick_control.mode", __builtin_offsetof(struct ciuki_joystick_control, mode), 48u},
    {"offsetof.ciuki_joystick_control.second_device", __builtin_offsetof(struct ciuki_joystick_control, second_device), 52u},
    {"offsetof.ciuki_joystick_control.second_generation", __builtin_offsetof(struct ciuki_joystick_control, second_generation), 56u},
    {"offsetof.ciuki_joystick_control.reserved", __builtin_offsetof(struct ciuki_joystick_control, reserved), 60u},
    {"offsetof.ciuki_joystick_control.position", __builtin_offsetof(struct ciuki_joystick_control, position), 64u},
    {"offsetof.ciuki_joystick_control.raw", __builtin_offsetof(struct ciuki_joystick_control, raw), 80u},
    {"constant.CIUKI_LPT_VERSION", CIUKI_LPT_VERSION, 1u},
    {"constant.CIUKI_LPT_MAX", CIUKI_LPT_MAX, 8u},
    {"constant.CIUKI_LPT_CHUNK", CIUKI_LPT_CHUNK, 256u},
    {"constant.LPT_GET_CONFIG", LPT_GET_CONFIG, 0x4c500101u},
    {"constant.LPT_SET_CONFIG", LPT_SET_CONFIG, 0x4c500102u},
    {"constant.LPT_GET_STATUS", LPT_GET_STATUS, 0x4c500103u},
    {"constant.LPT_INIT", LPT_INIT, 0x4c500104u},
    {"constant.CIUKI_LPT_SPP", CIUKI_LPT_SPP, 0u},
    {"constant.CIUKI_LPT_PS2", CIUKI_LPT_PS2, 1u},
    {"constant.CIUKI_LPT_EPP", CIUKI_LPT_EPP, 2u},
    {"constant.CIUKI_LPT_ECP", CIUKI_LPT_ECP, 3u},
    {"constant.CIUKI_LPT_BDA", CIUKI_LPT_BDA, 1u},
    {"constant.CIUKI_LPT_PNP", CIUKI_LPT_PNP, 2u},
    {"constant.CIUKI_LPT_PCI", CIUKI_LPT_PCI, 3u},
    {"constant.CIUKI_LPT_CAP_SPP", CIUKI_LPT_CAP_SPP, 1u},
    {"constant.CIUKI_LPT_CAP_PS2", CIUKI_LPT_CAP_PS2, 2u},
    {"constant.CIUKI_LPT_CAP_EPP", CIUKI_LPT_CAP_EPP, 4u},
    {"constant.CIUKI_LPT_CAP_ECP", CIUKI_LPT_CAP_ECP, 8u},
    {"constant.CIUKI_LPT_CAP_DMA", CIUKI_LPT_CAP_DMA, 16u},
    {"constant.CIUKI_LPT_READY", CIUKI_LPT_READY, 1u},
    {"constant.CIUKI_LPT_OPEN", CIUKI_LPT_OPEN, 2u},
    {"constant.CIUKI_LPT_VM", CIUKI_LPT_VM, 4u},
    {"constant.CIUKI_LPT_RAW", CIUKI_LPT_RAW, 8u},
    {"constant.CIUKI_LPT_QUARANTINED", CIUKI_LPT_QUARANTINED, 16u},
    {"constant.CIUKI_LPT_NO_DMA", CIUKI_LPT_NO_DMA, 0xffffffffu},
    {"sizeof.ciuki_lpt_config", sizeof(struct ciuki_lpt_config), 32u},
    {"alignof.ciuki_lpt_config", _Alignof(struct ciuki_lpt_config), 4u},
    {"offsetof.ciuki_lpt_config.version", __builtin_offsetof(struct ciuki_lpt_config, version), 0u},
    {"offsetof.ciuki_lpt_config.size", __builtin_offsetof(struct ciuki_lpt_config, size), 4u},
    {"offsetof.ciuki_lpt_config.mode", __builtin_offsetof(struct ciuki_lpt_config, mode), 8u},
    {"offsetof.ciuki_lpt_config.reverse", __builtin_offsetof(struct ciuki_lpt_config, reverse), 12u},
    {"offsetof.ciuki_lpt_config.timeout_ms", __builtin_offsetof(struct ciuki_lpt_config, timeout_ms), 16u},
    {"offsetof.ciuki_lpt_config.dma", __builtin_offsetof(struct ciuki_lpt_config, dma), 20u},
    {"offsetof.ciuki_lpt_config.address", __builtin_offsetof(struct ciuki_lpt_config, address), 24u},
    {"offsetof.ciuki_lpt_config.reserved", __builtin_offsetof(struct ciuki_lpt_config, reserved), 28u},
    {"sizeof.ciuki_lpt_init", sizeof(struct ciuki_lpt_init), 12u},
    {"alignof.ciuki_lpt_init", _Alignof(struct ciuki_lpt_init), 4u},
    {"offsetof.ciuki_lpt_init.version", __builtin_offsetof(struct ciuki_lpt_init, version), 0u},
    {"offsetof.ciuki_lpt_init.size", __builtin_offsetof(struct ciuki_lpt_init, size), 4u},
    {"offsetof.ciuki_lpt_init.reserved", __builtin_offsetof(struct ciuki_lpt_init, reserved), 8u},
    {"sizeof.ciuki_lpt_status", sizeof(struct ciuki_lpt_status), 64u},
    {"alignof.ciuki_lpt_status", _Alignof(struct ciuki_lpt_status), 4u},
    {"offsetof.ciuki_lpt_status.version", __builtin_offsetof(struct ciuki_lpt_status, version), 0u},
    {"offsetof.ciuki_lpt_status.size", __builtin_offsetof(struct ciuki_lpt_status, size), 4u},
    {"offsetof.ciuki_lpt_status.generation", __builtin_offsetof(struct ciuki_lpt_status, generation), 8u},
    {"offsetof.ciuki_lpt_status.number", __builtin_offsetof(struct ciuki_lpt_status, number), 12u},
    {"offsetof.ciuki_lpt_status.base", __builtin_offsetof(struct ciuki_lpt_status, base), 16u},
    {"offsetof.ciuki_lpt_status.base_hi", __builtin_offsetof(struct ciuki_lpt_status, base_hi), 20u},
    {"offsetof.ciuki_lpt_status.origin", __builtin_offsetof(struct ciuki_lpt_status, origin), 24u},
    {"offsetof.ciuki_lpt_status.capabilities", __builtin_offsetof(struct ciuki_lpt_status, capabilities), 28u},
    {"offsetof.ciuki_lpt_status.flags", __builtin_offsetof(struct ciuki_lpt_status, flags), 32u},
    {"offsetof.ciuki_lpt_status.status", __builtin_offsetof(struct ciuki_lpt_status, status), 36u},
    {"offsetof.ciuki_lpt_status.transferred", __builtin_offsetof(struct ciuki_lpt_status, transferred), 40u},
    {"offsetof.ciuki_lpt_status.fifo_depth", __builtin_offsetof(struct ciuki_lpt_status, fifo_depth), 44u},
    {"offsetof.ciuki_lpt_status.dma_channel", __builtin_offsetof(struct ciuki_lpt_status, dma_channel), 48u},
    {"offsetof.ciuki_lpt_status.owner_id", __builtin_offsetof(struct ciuki_lpt_status, owner_id), 52u},
    {"offsetof.ciuki_lpt_status.owner_generation", __builtin_offsetof(struct ciuki_lpt_status, owner_generation), 56u},
    {"offsetof.ciuki_lpt_status.reserved", __builtin_offsetof(struct ciuki_lpt_status, reserved), 60u},
    {"constant.CIUKI_POWER_STATUS", CIUKI_POWER_STATUS, 4u},
    {"constant.CIUKI_POWER_VERSION", CIUKI_POWER_VERSION, 1u},
    {"constant.CIUKI_POWER_UNKNOWN", CIUKI_POWER_UNKNOWN, 4294967295u},
    {"constant.CIUKI_POWER_FIRMWARE", CIUKI_POWER_FIRMWARE, 0u},
    {"constant.CIUKI_POWER_OWNED", CIUKI_POWER_OWNED, 1u},
    {"constant.CIUKI_POWER_QUARANTINED", CIUKI_POWER_QUARANTINED, 2u},
    {"constant.CIUKI_POWER_PENDING", CIUKI_POWER_PENDING, 3u},
    {"constant.CIUKI_POWER_BATTERIES", CIUKI_POWER_BATTERIES, 4u},
    {"constant.CIUKI_POWER_SESSION_SHIFT", CIUKI_POWER_SESSION_SHIFT, 16u},  /* fx-reboot-busy */
    {"constant.CIUKI_POWER_ACTION_MASK", CIUKI_POWER_ACTION_MASK, 65535u},
    {"constant.CIUKI_POWER_ZONES", CIUKI_POWER_ZONES, 8u},
    {"constant.CIUKI_POWER_PROVIDER_NONE", CIUKI_POWER_PROVIDER_NONE, 0u},
    {"constant.CIUKI_POWER_PROVIDER_ACPI", CIUKI_POWER_PROVIDER_ACPI, 1u},
    {"constant.CIUKI_POWER_PROVIDER_APM", CIUKI_POWER_PROVIDER_APM, 2u},
    {"constant.CIUKI_POWER_AC_BACKUP", CIUKI_POWER_AC_BACKUP, 2u},
    {"constant.CIUKI_POWER_UNIT_PERCENT", CIUKI_POWER_UNIT_PERCENT, 2u},
    {"sizeof.ciuki_power_battery", sizeof(struct ciuki_power_battery), 40u},
    {"alignof.ciuki_power_battery", _Alignof(struct ciuki_power_battery), 4u},
    {"offsetof.ciuki_power_battery.id", __builtin_offsetof(struct ciuki_power_battery, id), 0u},
    {"offsetof.ciuki_power_battery.present", __builtin_offsetof(struct ciuki_power_battery, present), 4u},
    {"offsetof.ciuki_power_battery.unit", __builtin_offsetof(struct ciuki_power_battery, unit), 8u},
    {"offsetof.ciuki_power_battery.state", __builtin_offsetof(struct ciuki_power_battery, state), 12u},
    {"offsetof.ciuki_power_battery.design", __builtin_offsetof(struct ciuki_power_battery, design), 16u},
    {"offsetof.ciuki_power_battery.full", __builtin_offsetof(struct ciuki_power_battery, full), 20u},
    {"offsetof.ciuki_power_battery.remaining", __builtin_offsetof(struct ciuki_power_battery, remaining), 24u},
    {"offsetof.ciuki_power_battery.rate", __builtin_offsetof(struct ciuki_power_battery, rate), 28u},
    {"offsetof.ciuki_power_battery.voltage", __builtin_offsetof(struct ciuki_power_battery, voltage), 32u},
    {"offsetof.ciuki_power_battery.seconds", __builtin_offsetof(struct ciuki_power_battery, seconds), 36u},
    {"sizeof.ciuki_power_zone", sizeof(struct ciuki_power_zone), 68u},
    {"alignof.ciuki_power_zone", _Alignof(struct ciuki_power_zone), 4u},
    {"offsetof.ciuki_power_zone.id", __builtin_offsetof(struct ciuki_power_zone, id), 0u},
    {"offsetof.ciuki_power_zone.temperature", __builtin_offsetof(struct ciuki_power_zone, temperature), 4u},
    {"offsetof.ciuki_power_zone.critical", __builtin_offsetof(struct ciuki_power_zone, critical), 8u},
    {"offsetof.ciuki_power_zone.hot", __builtin_offsetof(struct ciuki_power_zone, hot), 12u},
    {"offsetof.ciuki_power_zone.passive", __builtin_offsetof(struct ciuki_power_zone, passive), 16u},
    {"offsetof.ciuki_power_zone.active", __builtin_offsetof(struct ciuki_power_zone, active), 20u},
    {"offsetof.ciuki_power_zone.cooling", __builtin_offsetof(struct ciuki_power_zone, cooling), 60u},
    {"offsetof.ciuki_power_zone.passive_delta", __builtin_offsetof(struct ciuki_power_zone, passive_delta), 64u},
    {"sizeof.ciuki_power_status", sizeof(struct ciuki_power_status), 756u},
    {"alignof.ciuki_power_status", _Alignof(struct ciuki_power_status), 4u},
    {"offsetof.ciuki_power_status.version", __builtin_offsetof(struct ciuki_power_status, version), 0u},
    {"offsetof.ciuki_power_status.size", __builtin_offsetof(struct ciuki_power_status, size), 4u},
    {"offsetof.ciuki_power_status.ownership", __builtin_offsetof(struct ciuki_power_status, ownership), 8u},
    {"offsetof.ciuki_power_status.error", __builtin_offsetof(struct ciuki_power_status, error), 12u},
    {"offsetof.ciuki_power_status.sequence", __builtin_offsetof(struct ciuki_power_status, sequence), 16u},
    {"offsetof.ciuki_power_status.shutdown_requests", __builtin_offsetof(struct ciuki_power_status, shutdown_requests), 20u},
    {"offsetof.ciuki_power_status.ac_online", __builtin_offsetof(struct ciuki_power_status, ac_online), 24u},
    {"offsetof.ciuki_power_status.lid_open", __builtin_offsetof(struct ciuki_power_status, lid_open), 28u},
    {"offsetof.ciuki_power_status.battery_count", __builtin_offsetof(struct ciuki_power_status, battery_count), 32u},
    {"offsetof.ciuki_power_status.zone_count", __builtin_offsetof(struct ciuki_power_status, zone_count), 36u},
    {"offsetof.ciuki_power_status.event_overflows", __builtin_offsetof(struct ciuki_power_status, event_overflows), 40u},
    {"offsetof.ciuki_power_status.provider", __builtin_offsetof(struct ciuki_power_status, provider), 44u},
    {"offsetof.ciuki_power_status.reserved", __builtin_offsetof(struct ciuki_power_status, reserved), 48u},
    {"offsetof.ciuki_power_status.batteries", __builtin_offsetof(struct ciuki_power_status, batteries), 52u},
    {"offsetof.ciuki_power_status.zones", __builtin_offsetof(struct ciuki_power_status, zones), 212u},
    /* G11 power policy (call 73 actions 5-7). */
    {"constant.CIUKI_POWER_STANDBY", CIUKI_POWER_STANDBY, 5u},
    {"constant.CIUKI_POWER_HIBERNATE", CIUKI_POWER_HIBERNATE, 11u},
    {"constant.CIUKI_POWER_CAN_HIBERNATE", CIUKI_POWER_CAN_HIBERNATE, 32u},
    {"constant.CIUKI_POWER_POLICY", CIUKI_POWER_POLICY, 6u},
    {"constant.CIUKI_POWER_EVENTS", CIUKI_POWER_EVENTS, 7u},
    {"constant.CIUKI_POWER_CANCEL_STANDBY", CIUKI_POWER_CANCEL_STANDBY, 8u},
    {"constant.CIUKI_POWER_END_SESSION", CIUKI_POWER_END_SESSION, 12u},
    {"constant.CIUKI_POWER_CANCEL_END_SESSION", CIUKI_POWER_CANCEL_END_SESSION, 13u},
    {"constant.CIUKI_POWER_FORCE_REBOOT", CIUKI_POWER_FORCE_REBOOT, 9u},
    {"constant.CIUKI_POWER_FORCE_OFF", CIUKI_POWER_FORCE_OFF, 10u},
    {"constant.CIUKI_POWER_CAN_STANDBY", CIUKI_POWER_CAN_STANDBY, 16u},
    {"constant.CIUKI_POWER_POLICY_VERSION", CIUKI_POWER_POLICY_VERSION, 1u},
    {"constant.CIUKI_POWER_EVENTS_VERSION", CIUKI_POWER_EVENTS_VERSION, 1u},
    {"constant.CIUKI_POWER_STANDBY_AVAILABLE", CIUKI_POWER_STANDBY_AVAILABLE, 0u},
    {"constant.CIUKI_POWER_STANDBY_NO_PROVIDER", CIUKI_POWER_STANDBY_NO_PROVIDER, 1u},
    {"constant.CIUKI_POWER_STANDBY_NO_FIRMWARE", CIUKI_POWER_STANDBY_NO_FIRMWARE, 2u},
    {"constant.CIUKI_POWER_STANDBY_NO_RESUME", CIUKI_POWER_STANDBY_NO_RESUME, 3u},
    {"sizeof.ciuki_power_policy", sizeof(struct ciuki_power_policy), 32u},
    {"alignof.ciuki_power_policy", _Alignof(struct ciuki_power_policy), 4u},
    {"offsetof.ciuki_power_policy.version", __builtin_offsetof(struct ciuki_power_policy, version), 0u},
    {"offsetof.ciuki_power_policy.size", __builtin_offsetof(struct ciuki_power_policy, size), 4u},
    {"offsetof.ciuki_power_policy.disk_seconds", __builtin_offsetof(struct ciuki_power_policy, disk_seconds), 8u},
    {"offsetof.ciuki_power_policy.disks", __builtin_offsetof(struct ciuki_power_policy, disks), 12u},
    {"offsetof.ciuki_power_policy.refused", __builtin_offsetof(struct ciuki_power_policy, refused), 16u},
    {"offsetof.ciuki_power_policy.applied_seconds", __builtin_offsetof(struct ciuki_power_policy, applied_seconds), 20u},
    {"offsetof.ciuki_power_policy.error", __builtin_offsetof(struct ciuki_power_policy, error), 24u},
    {"offsetof.ciuki_power_policy.reserved", __builtin_offsetof(struct ciuki_power_policy, reserved), 28u},
    /* fx-ndis round 11: POLICY version 2 (the console desktop's power settings). */
    {"constant.CIUKI_POWER_POLICY_VERSION2", CIUKI_POWER_POLICY_VERSION2, 2u},
    {"constant.CIUKI_POWER_ACTION_NONE", CIUKI_POWER_ACTION_NONE, 0u},
    {"constant.CIUKI_POWER_ACTION_STANDBY", CIUKI_POWER_ACTION_STANDBY, 1u},
    {"constant.CIUKI_POWER_ACTION_SHUTDOWN", CIUKI_POWER_ACTION_SHUTDOWN, 2u},
    {"constant.CIUKI_POWER_ACTION_HIBERNATE", CIUKI_POWER_ACTION_HIBERNATE, 3u},
    {"constant.CIUKI_POWER_ALARM_SOUND", CIUKI_POWER_ALARM_SOUND, 1u},
    {"constant.CIUKI_POWER_ALARM_MESSAGE", CIUKI_POWER_ALARM_MESSAGE, 2u},
    {"constant.CIUKI_POWER_ALARM_FORCE", CIUKI_POWER_ALARM_FORCE, 4u},
    {"constant.CIUKI_POWER_SETTINGS_PASSWORD", CIUKI_POWER_SETTINGS_PASSWORD, 1u},
    {"constant.CIUKI_POWER_SETTINGS_HIBERNATE", CIUKI_POWER_SETTINGS_HIBERNATE, 2u},
    {"sizeof.ciuki_power_alarm_policy", sizeof(struct ciuki_power_alarm_policy), 16u},
    {"alignof.ciuki_power_alarm_policy", _Alignof(struct ciuki_power_alarm_policy), 4u},
    {"offsetof.ciuki_power_alarm_policy.enabled", __builtin_offsetof(struct ciuki_power_alarm_policy, enabled), 0u},
    {"offsetof.ciuki_power_alarm_policy.level", __builtin_offsetof(struct ciuki_power_alarm_policy, level), 4u},
    {"offsetof.ciuki_power_alarm_policy.action", __builtin_offsetof(struct ciuki_power_alarm_policy, action), 8u},
    {"offsetof.ciuki_power_alarm_policy.flags", __builtin_offsetof(struct ciuki_power_alarm_policy, flags), 12u},
    {"sizeof.ciuki_power_policy2", sizeof(struct ciuki_power_policy2), 104u},
    {"alignof.ciuki_power_policy2", _Alignof(struct ciuki_power_policy2), 4u},
    {"offsetof.ciuki_power_policy2.policy", __builtin_offsetof(struct ciuki_power_policy2, policy), 0u},
    {"offsetof.ciuki_power_policy2.standby_seconds", __builtin_offsetof(struct ciuki_power_policy2, standby_seconds), 32u},
    {"offsetof.ciuki_power_policy2.monitor_seconds", __builtin_offsetof(struct ciuki_power_policy2, monitor_seconds), 40u},
    {"offsetof.ciuki_power_policy2.disk_timeout", __builtin_offsetof(struct ciuki_power_policy2, disk_timeout), 48u},
    {"offsetof.ciuki_power_policy2.power_button", __builtin_offsetof(struct ciuki_power_policy2, power_button), 56u},
    {"offsetof.ciuki_power_policy2.lid", __builtin_offsetof(struct ciuki_power_policy2, lid), 60u},
    {"offsetof.ciuki_power_policy2.settings", __builtin_offsetof(struct ciuki_power_policy2, settings), 64u},
    {"offsetof.ciuki_power_policy2.reserved", __builtin_offsetof(struct ciuki_power_policy2, reserved), 68u},
    {"offsetof.ciuki_power_policy2.low", __builtin_offsetof(struct ciuki_power_policy2, low), 72u},
    {"offsetof.ciuki_power_policy2.critical", __builtin_offsetof(struct ciuki_power_policy2, critical), 88u},
    {"sizeof.ciuki_power_events", sizeof(struct ciuki_power_events), 40u},
    {"alignof.ciuki_power_events", _Alignof(struct ciuki_power_events), 4u},
    {"offsetof.ciuki_power_events.version", __builtin_offsetof(struct ciuki_power_events, version), 0u},
    {"offsetof.ciuki_power_events.size", __builtin_offsetof(struct ciuki_power_events, size), 4u},
    {"offsetof.ciuki_power_events.sleep_requests", __builtin_offsetof(struct ciuki_power_events, sleep_requests), 8u},
    {"offsetof.ciuki_power_events.battery_low", __builtin_offsetof(struct ciuki_power_events, battery_low), 12u},
    {"offsetof.ciuki_power_events.critical", __builtin_offsetof(struct ciuki_power_events, critical), 16u},
    {"offsetof.ciuki_power_events.resumes", __builtin_offsetof(struct ciuki_power_events, resumes), 20u},
    {"offsetof.ciuki_power_events.status_changes", __builtin_offsetof(struct ciuki_power_events, status_changes), 24u},
    {"offsetof.ciuki_power_events.standby_reason", __builtin_offsetof(struct ciuki_power_events, standby_reason), 28u},
    {"offsetof.ciuki_power_events.disk_seconds", __builtin_offsetof(struct ciuki_power_events, disk_seconds), 32u},
    {"offsetof.ciuki_power_events.settings", __builtin_offsetof(struct ciuki_power_events, settings), 36u},
    {"sizeof.ciuki_backlight", sizeof(struct ciuki_backlight), 56u},
    {"alignof.ciuki_backlight", _Alignof(struct ciuki_backlight), 4u},
    {"offsetof.ciuki_backlight.version", __builtin_offsetof(struct ciuki_backlight, version), 0u},
    {"offsetof.ciuki_backlight.size", __builtin_offsetof(struct ciuki_backlight, size), 4u},
    {"offsetof.ciuki_backlight.method", __builtin_offsetof(struct ciuki_backlight, method), 8u},
    {"offsetof.ciuki_backlight.flags", __builtin_offsetof(struct ciuki_backlight, flags), 12u},
    {"offsetof.ciuki_backlight.levels", __builtin_offsetof(struct ciuki_backlight, levels), 16u},
    {"offsetof.ciuki_backlight.current", __builtin_offsetof(struct ciuki_backlight, current), 20u},
    {"offsetof.ciuki_backlight.requested", __builtin_offsetof(struct ciuki_backlight, requested), 24u},
    {"offsetof.ciuki_backlight.ac_level", __builtin_offsetof(struct ciuki_backlight, ac_level), 28u},
    {"offsetof.ciuki_backlight.battery_level", __builtin_offsetof(struct ciuki_backlight, battery_level), 32u},
    {"offsetof.ciuki_backlight.percent", __builtin_offsetof(struct ciuki_backlight, percent), 36u},
    {"offsetof.ciuki_backlight.changes", __builtin_offsetof(struct ciuki_backlight, changes), 40u},
    {"offsetof.ciuki_backlight.sequence", __builtin_offsetof(struct ciuki_backlight, sequence), 44u},
    {"offsetof.ciuki_backlight.error", __builtin_offsetof(struct ciuki_backlight, error), 48u},
    {"offsetof.ciuki_backlight.reserved", __builtin_offsetof(struct ciuki_backlight, reserved), 52u},
    {"constant.CIUKI_POWER_BRIGHTNESS", CIUKI_POWER_BRIGHTNESS, 14u},
    {"constant.CIUKI_POWER_BRIGHTNESS_SET", CIUKI_POWER_BRIGHTNESS_SET, 15u},
    {"constant.CIUKI_BACKLIGHT_VERSION", CIUKI_BACKLIGHT_VERSION, 1u},
    {"constant.CIUKI_BACKLIGHT_NONE", CIUKI_BACKLIGHT_NONE, 0u},
    {"constant.CIUKI_BACKLIGHT_ACPI", CIUKI_BACKLIGHT_ACPI, 1u},
    {"constant.CIUKI_BACKLIGHT_THINKPAD", CIUKI_BACKLIGHT_THINKPAD, 2u},
    {"constant.CIUKI_BACKLIGHT_NATIVE", CIUKI_BACKLIGHT_NATIVE, 3u},
    {"constant.CIUKI_BACKLIGHT_CAN_SET", CIUKI_BACKLIGHT_CAN_SET, 1u},
    {"constant.CIUKI_BACKLIGHT_HOTKEYS", CIUKI_BACKLIGHT_HOTKEYS, 2u},
    {"constant.CIUKI_BACKLIGHT_PENDING", CIUKI_BACKLIGHT_PENDING, 4u},
    /* fx-sshfix round 2: the system power manager's sleep request (call 73 SYSTEM). */
    {"sizeof.ciuki_power_system", sizeof(struct ciuki_power_system), 64u},
    {"alignof.ciuki_power_system", _Alignof(struct ciuki_power_system), 4u},
    {"offsetof.ciuki_power_system.version", __builtin_offsetof(struct ciuki_power_system, version), 0u},
    {"offsetof.ciuki_power_system.size", __builtin_offsetof(struct ciuki_power_system, size), 4u},
    {"offsetof.ciuki_power_system.op", __builtin_offsetof(struct ciuki_power_system, op), 8u},
    {"offsetof.ciuki_power_system.action", __builtin_offsetof(struct ciuki_power_system, action), 12u},
    {"offsetof.ciuki_power_system.serial", __builtin_offsetof(struct ciuki_power_system, serial), 16u},
    {"offsetof.ciuki_power_system.state", __builtin_offsetof(struct ciuki_power_system, state), 20u},
    {"offsetof.ciuki_power_system.route", __builtin_offsetof(struct ciuki_power_system, route), 24u},
    {"offsetof.ciuki_power_system.result", __builtin_offsetof(struct ciuki_power_system, result), 28u},
    {"offsetof.ciuki_power_system.console_session", __builtin_offsetof(struct ciuki_power_system, console_session), 32u},
    {"offsetof.ciuki_power_system.console_uid", __builtin_offsetof(struct ciuki_power_system, console_uid), 36u},
    {"offsetof.ciuki_power_system.console_state", __builtin_offsetof(struct ciuki_power_system, console_state), 40u},
    {"offsetof.ciuki_power_system.requester_uid", __builtin_offsetof(struct ciuki_power_system, requester_uid), 44u},
    {"offsetof.ciuki_power_system.requester_pid", __builtin_offsetof(struct ciuki_power_system, requester_pid), 48u},
    {"offsetof.ciuki_power_system.flags", __builtin_offsetof(struct ciuki_power_system, flags), 52u},
    {"offsetof.ciuki_power_system.reserved", __builtin_offsetof(struct ciuki_power_system, reserved), 56u},
    {"constant.CIUKI_POWER_SYSTEM", CIUKI_POWER_SYSTEM, 16u},
    {"constant.CIUKI_POWER_SYSTEM_VERSION", CIUKI_POWER_SYSTEM_VERSION, 1u},
    {"constant.CIUKI_POWER_SYSTEM_REQUEST", CIUKI_POWER_SYSTEM_REQUEST, 1u},
    {"constant.CIUKI_POWER_SYSTEM_STATUS", CIUKI_POWER_SYSTEM_STATUS, 2u},
    {"constant.CIUKI_POWER_SYSTEM_CANCEL", CIUKI_POWER_SYSTEM_CANCEL, 3u},
    {"constant.CIUKI_POWER_SYSTEM_CLAIM", CIUKI_POWER_SYSTEM_CLAIM, 4u},
    {"constant.CIUKI_POWER_SYSTEM_DONE", CIUKI_POWER_SYSTEM_DONE, 5u},
    {"constant.CIUKI_POWER_SYSTEM_IDLE", CIUKI_POWER_SYSTEM_IDLE, 0u},
    {"constant.CIUKI_POWER_SYSTEM_POSTED", CIUKI_POWER_SYSTEM_POSTED, 1u},
    {"constant.CIUKI_POWER_SYSTEM_RUNNING", CIUKI_POWER_SYSTEM_RUNNING, 2u},
    {"constant.CIUKI_POWER_SYSTEM_ENDED", CIUKI_POWER_SYSTEM_ENDED, 3u},
    {"constant.CIUKI_POWER_SYSTEM_DIRECT", CIUKI_POWER_SYSTEM_DIRECT, 1u},
    {"constant.CIUKI_POWER_SYSTEM_DESKTOP", CIUKI_POWER_SYSTEM_DESKTOP, 2u},
    {"constant.CIUKI_POWER_SYSTEM_CLAIM_MS", CIUKI_POWER_SYSTEM_CLAIM_MS, 10000u},
    {"constant.CIUKI_POWER_SYSTEM_FORCE", CIUKI_POWER_SYSTEM_FORCE, 1u},
    /* fx-idlework2: /dev/session readiness and the native directory watch. */
    {"sizeof.ciuki_session_events", sizeof(struct ciuki_session_events), 32u},
    {"alignof.ciuki_session_events", _Alignof(struct ciuki_session_events), 4u},
    {"offsetof.ciuki_session_events.version", __builtin_offsetof(struct ciuki_session_events, version), 0u},
    {"offsetof.ciuki_session_events.size", __builtin_offsetof(struct ciuki_session_events, size), 4u},
    {"offsetof.ciuki_session_events.serial", __builtin_offsetof(struct ciuki_session_events, serial), 8u},
    {"offsetof.ciuki_session_events.screen", __builtin_offsetof(struct ciuki_session_events, screen), 12u},
    {"offsetof.ciuki_session_events.power", __builtin_offsetof(struct ciuki_session_events, power), 16u},
    {"offsetof.ciuki_session_events.backlight", __builtin_offsetof(struct ciuki_session_events, backlight), 20u},
    {"offsetof.ciuki_session_events.reserved", __builtin_offsetof(struct ciuki_session_events, reserved), 24u},
    {"sizeof.ciuki_dir_watch", sizeof(struct ciuki_dir_watch), 24u},
    {"alignof.ciuki_dir_watch", _Alignof(struct ciuki_dir_watch), 4u},
    {"offsetof.ciuki_dir_watch.version", __builtin_offsetof(struct ciuki_dir_watch, version), 0u},
    {"offsetof.ciuki_dir_watch.size", __builtin_offsetof(struct ciuki_dir_watch, size), 4u},
    {"offsetof.ciuki_dir_watch.filter", __builtin_offsetof(struct ciuki_dir_watch, filter), 8u},
    {"offsetof.ciuki_dir_watch.subtree", __builtin_offsetof(struct ciuki_dir_watch, subtree), 12u},
    {"offsetof.ciuki_dir_watch.flags", __builtin_offsetof(struct ciuki_dir_watch, flags), 16u},
    {"offsetof.ciuki_dir_watch.reserved", __builtin_offsetof(struct ciuki_dir_watch, reserved), 20u},
    {"constant.CIUKI_SESSION_VERSION", CIUKI_SESSION_VERSION, 1u},
    {"constant.SESSION_GET_EVENTS", SESSION_GET_EVENTS, 21249u},
    {"constant.CIUKI_DIR_WATCH_VERSION", CIUKI_DIR_WATCH_VERSION, 1u},
    {"constant.CIUKI_DIR_WATCH", CIUKI_DIR_WATCH, 17921u},
    {"constant.CIUKI_DIR_NOTIFY_FILE_NAME", CIUKI_DIR_NOTIFY_FILE_NAME, 1u},
    {"constant.CIUKI_DIR_NOTIFY_DIR_NAME", CIUKI_DIR_NOTIFY_DIR_NAME, 2u},
    {"constant.CIUKI_DIR_NOTIFY_ATTRIBUTES", CIUKI_DIR_NOTIFY_ATTRIBUTES, 4u},
    {"constant.CIUKI_DIR_NOTIFY_SIZE", CIUKI_DIR_NOTIFY_SIZE, 8u},
    {"constant.CIUKI_DIR_NOTIFY_LAST_WRITE", CIUKI_DIR_NOTIFY_LAST_WRITE, 16u},
    {"constant.CIUKI_DIR_NOTIFY_LAST_ACCESS", CIUKI_DIR_NOTIFY_LAST_ACCESS, 32u},
    {"constant.CIUKI_DIR_NOTIFY_CREATION", CIUKI_DIR_NOTIFY_CREATION, 64u},
    {"constant.CIUKI_DIR_NOTIFY_SECURITY", CIUKI_DIR_NOTIFY_SECURITY, 256u},
    {"constant.CIUKI_DIR_NOTIFY_ALL", CIUKI_DIR_NOTIFY_ALL, 383u},
    {"constant.CIUKI_DIR_WATCH_LEVELS", CIUKI_DIR_WATCH_LEVELS, 8u},   /* fx-q3cpu2 round 2 */
    {"constant.CIUKI_DIR_WATCH_WIDE", CIUKI_DIR_WATCH_WIDE, 1u},
    {"constant.CIUKI_PPP_VERSION", CIUKI_PPP_VERSION, 1u},
    {"constant.CIUKI_PPP_CHUNK", CIUKI_PPP_CHUNK, 1024u},
    {"constant.COM_PPP_START", COM_PPP_START, 1129251329u},
    {"constant.COM_PPP_INPUT", COM_PPP_INPUT, 1129251330u},
    {"constant.COM_PPP_OUTPUT", COM_PPP_OUTPUT, 1129251331u},
    {"constant.COM_PPP_STATUS", COM_PPP_STATUS, 1129251332u},
    {"constant.COM_PPP_STOP", COM_PPP_STOP, 1129251333u},
    {"constant.CIUKI_PPP_DEFAULT_ROUTE", CIUKI_PPP_DEFAULT_ROUTE, 1u},
    {"constant.CIUKI_PPP_PEER_DNS", CIUKI_PPP_PEER_DNS, 2u},
    {"constant.CIUKI_PPP_VJ", CIUKI_PPP_VJ, 4u},
    {"constant.CIUKI_PPP_COMPRESS", CIUKI_PPP_COMPRESS, 8u},
    {"constant.CIUKI_PPP_AUTH_PAP", CIUKI_PPP_AUTH_PAP, 1u},
    {"constant.CIUKI_PPP_AUTH_CHAP", CIUKI_PPP_AUTH_CHAP, 2u},
    {"constant.CIUKI_PPP_AUTH_MSCHAP", CIUKI_PPP_AUTH_MSCHAP, 4u},
    {"constant.CIUKI_PPP_AUTH_MSCHAP2", CIUKI_PPP_AUTH_MSCHAP2, 8u},
    {"constant.CIUKI_PPP_IDLE", CIUKI_PPP_IDLE, 0u},
    {"constant.CIUKI_PPP_CONNECTING", CIUKI_PPP_CONNECTING, 1u},
    {"constant.CIUKI_PPP_CONNECTED", CIUKI_PPP_CONNECTED, 2u},
    {"constant.CIUKI_PPP_CLOSING", CIUKI_PPP_CLOSING, 3u},
    {"constant.CIUKI_PPP_FAILED", CIUKI_PPP_FAILED, 4u},
    {"sizeof.ciuki_ppp_config", sizeof(struct ciuki_ppp_config), 168u},
    {"alignof.ciuki_ppp_config", _Alignof(struct ciuki_ppp_config), 4u},
    {"offsetof.ciuki_ppp_config.version", __builtin_offsetof(struct ciuki_ppp_config, version), 0u},
    {"offsetof.ciuki_ppp_config.size", __builtin_offsetof(struct ciuki_ppp_config, size), 4u},
    {"offsetof.ciuki_ppp_config.token", __builtin_offsetof(struct ciuki_ppp_config, token), 8u},
    {"offsetof.ciuki_ppp_config.flags", __builtin_offsetof(struct ciuki_ppp_config, flags), 12u},
    {"offsetof.ciuki_ppp_config.authentication", __builtin_offsetof(struct ciuki_ppp_config, authentication), 16u},
    {"offsetof.ciuki_ppp_config.address", __builtin_offsetof(struct ciuki_ppp_config, address), 20u},
    {"offsetof.ciuki_ppp_config.dns", __builtin_offsetof(struct ciuki_ppp_config, dns), 24u},
    {"offsetof.ciuki_ppp_config.username", __builtin_offsetof(struct ciuki_ppp_config, username), 32u},
    {"offsetof.ciuki_ppp_config.password", __builtin_offsetof(struct ciuki_ppp_config, password), 96u},
    {"offsetof.ciuki_ppp_config.reserved", __builtin_offsetof(struct ciuki_ppp_config, reserved), 160u},
    {"sizeof.ciuki_ppp_status", sizeof(struct ciuki_ppp_status), 64u},
    {"alignof.ciuki_ppp_status", _Alignof(struct ciuki_ppp_status), 4u},
    {"offsetof.ciuki_ppp_status.version", __builtin_offsetof(struct ciuki_ppp_status, version), 0u},
    {"offsetof.ciuki_ppp_status.size", __builtin_offsetof(struct ciuki_ppp_status, size), 4u},
    {"offsetof.ciuki_ppp_status.token", __builtin_offsetof(struct ciuki_ppp_status, token), 8u},
    {"offsetof.ciuki_ppp_status.state", __builtin_offsetof(struct ciuki_ppp_status, state), 12u},
    {"offsetof.ciuki_ppp_status.phase", __builtin_offsetof(struct ciuki_ppp_status, phase), 16u},
    {"offsetof.ciuki_ppp_status.error", __builtin_offsetof(struct ciuki_ppp_status, error), 20u},
    {"offsetof.ciuki_ppp_status.address", __builtin_offsetof(struct ciuki_ppp_status, address), 24u},
    {"offsetof.ciuki_ppp_status.peer", __builtin_offsetof(struct ciuki_ppp_status, peer), 28u},
    {"offsetof.ciuki_ppp_status.dns", __builtin_offsetof(struct ciuki_ppp_status, dns), 32u},
    {"offsetof.ciuki_ppp_status.received", __builtin_offsetof(struct ciuki_ppp_status, received), 40u},
    {"offsetof.ciuki_ppp_status.transmitted", __builtin_offsetof(struct ciuki_ppp_status, transmitted), 48u},
    {"offsetof.ciuki_ppp_status.dropped", __builtin_offsetof(struct ciuki_ppp_status, dropped), 56u},
    {"offsetof.ciuki_ppp_status.reserved", __builtin_offsetof(struct ciuki_ppp_status, reserved), 60u},
    {"sizeof.ciuki_ppp_data", sizeof(struct ciuki_ppp_data), 1040u},
    {"alignof.ciuki_ppp_data", _Alignof(struct ciuki_ppp_data), 4u},
    {"offsetof.ciuki_ppp_data.version", __builtin_offsetof(struct ciuki_ppp_data, version), 0u},
    {"offsetof.ciuki_ppp_data.size", __builtin_offsetof(struct ciuki_ppp_data, size), 4u},
    {"offsetof.ciuki_ppp_data.token", __builtin_offsetof(struct ciuki_ppp_data, token), 8u},
    {"offsetof.ciuki_ppp_data.length", __builtin_offsetof(struct ciuki_ppp_data, length), 12u},
    {"offsetof.ciuki_ppp_data.data", __builtin_offsetof(struct ciuki_ppp_data, data), 16u},
    {"constant.CIUKI_COM_VERSION", CIUKI_COM_VERSION, 1u},
    {"constant.CIUKI_COM_MAX", CIUKI_COM_MAX, 8u},
    {"constant.CIUKI_COM_QUEUE", CIUKI_COM_QUEUE, 1024u},
    {"constant.COM_GET_LINE", COM_GET_LINE, 0x434f0101u},
    {"constant.COM_SET_LINE", COM_SET_LINE, 0x434f0102u},
    {"constant.COM_GET_STATUS", COM_GET_STATUS, 0x434f0103u},
    {"constant.COM_SET_MODEM", COM_SET_MODEM, 0x434f0104u},
    {"constant.CIUKI_COM_DTR", CIUKI_COM_DTR, 1u},
    {"constant.CIUKI_COM_RTS", CIUKI_COM_RTS, 2u},
    {"constant.CIUKI_COM_RTS_CTS", CIUKI_COM_RTS_CTS, 8u},
    {"constant.CIUKI_COM_BREAK", CIUKI_COM_BREAK, 4u},
    {"constant.CIUKI_COM_LOGGER", CIUKI_COM_LOGGER, 1u},
    {"constant.CIUKI_COM_OPEN", CIUKI_COM_OPEN, 2u},
    {"constant.CIUKI_COM_READY", CIUKI_COM_READY, 4u},
    {"constant.CIUKI_COM_QUARANTINED", CIUKI_COM_QUARANTINED, 8u},
    {"sizeof.ciuki_com_line", sizeof(struct ciuki_com_line), 40u},
    {"alignof.ciuki_com_line", _Alignof(struct ciuki_com_line), 4u},
    {"offsetof.ciuki_com_line.version", __builtin_offsetof(struct ciuki_com_line, version), 0u},
    {"offsetof.ciuki_com_line.size", __builtin_offsetof(struct ciuki_com_line, size), 4u},
    {"offsetof.ciuki_com_line.baud", __builtin_offsetof(struct ciuki_com_line, baud), 8u},
    {"offsetof.ciuki_com_line.data_bits", __builtin_offsetof(struct ciuki_com_line, data_bits), 12u},
    {"offsetof.ciuki_com_line.stop_bits", __builtin_offsetof(struct ciuki_com_line, stop_bits), 16u},
    {"offsetof.ciuki_com_line.parity", __builtin_offsetof(struct ciuki_com_line, parity), 20u},
    {"offsetof.ciuki_com_line.rx_trigger", __builtin_offsetof(struct ciuki_com_line, rx_trigger), 24u},
    {"offsetof.ciuki_com_line.read_timeout_ms", __builtin_offsetof(struct ciuki_com_line, read_timeout_ms), 28u},
    {"offsetof.ciuki_com_line.write_timeout_ms", __builtin_offsetof(struct ciuki_com_line, write_timeout_ms), 32u},
    {"offsetof.ciuki_com_line.reserved", __builtin_offsetof(struct ciuki_com_line, reserved), 36u},
    {"sizeof.ciuki_com_modem", sizeof(struct ciuki_com_modem), 16u},
    {"alignof.ciuki_com_modem", _Alignof(struct ciuki_com_modem), 4u},
    {"offsetof.ciuki_com_modem.version", __builtin_offsetof(struct ciuki_com_modem, version), 0u},
    {"offsetof.ciuki_com_modem.size", __builtin_offsetof(struct ciuki_com_modem, size), 4u},
    {"offsetof.ciuki_com_modem.outputs", __builtin_offsetof(struct ciuki_com_modem, outputs), 8u},
    {"offsetof.ciuki_com_modem.reserved", __builtin_offsetof(struct ciuki_com_modem, reserved), 12u},
    {"sizeof.ciuki_com_status", sizeof(struct ciuki_com_status), 80u},
    {"alignof.ciuki_com_status", _Alignof(struct ciuki_com_status), 4u},
    {"offsetof.ciuki_com_status.version", __builtin_offsetof(struct ciuki_com_status, version), 0u},
    {"offsetof.ciuki_com_status.size", __builtin_offsetof(struct ciuki_com_status, size), 4u},
    {"offsetof.ciuki_com_status.generation", __builtin_offsetof(struct ciuki_com_status, generation), 8u},
    {"offsetof.ciuki_com_status.number", __builtin_offsetof(struct ciuki_com_status, number), 12u},
    {"offsetof.ciuki_com_status.base", __builtin_offsetof(struct ciuki_com_status, base), 16u},
    {"offsetof.ciuki_com_status.irq", __builtin_offsetof(struct ciuki_com_status, irq), 20u},
    {"offsetof.ciuki_com_status.origin", __builtin_offsetof(struct ciuki_com_status, origin), 24u},
    {"offsetof.ciuki_com_status.chip", __builtin_offsetof(struct ciuki_com_status, chip), 28u},
    {"offsetof.ciuki_com_status.fifo_depth", __builtin_offsetof(struct ciuki_com_status, fifo_depth), 32u},
    {"offsetof.ciuki_com_status.flags", __builtin_offsetof(struct ciuki_com_status, flags), 36u},
    {"offsetof.ciuki_com_status.modem", __builtin_offsetof(struct ciuki_com_status, modem), 40u},
    {"offsetof.ciuki_com_status.errors", __builtin_offsetof(struct ciuki_com_status, errors), 44u},
    {"offsetof.ciuki_com_status.rx_queued", __builtin_offsetof(struct ciuki_com_status, rx_queued), 48u},
    {"offsetof.ciuki_com_status.tx_queued", __builtin_offsetof(struct ciuki_com_status, tx_queued), 52u},
    {"offsetof.ciuki_com_status.rx_capacity", __builtin_offsetof(struct ciuki_com_status, rx_capacity), 56u},
    {"offsetof.ciuki_com_status.tx_capacity", __builtin_offsetof(struct ciuki_com_status, tx_capacity), 60u},
    {"offsetof.ciuki_com_status.received", __builtin_offsetof(struct ciuki_com_status, received), 64u},
    {"offsetof.ciuki_com_status.transmitted", __builtin_offsetof(struct ciuki_com_status, transmitted), 68u},
    {"offsetof.ciuki_com_status.dropped", __builtin_offsetof(struct ciuki_com_status, dropped), 72u},
    {"offsetof.ciuki_com_status.reserved", __builtin_offsetof(struct ciuki_com_status, reserved), 76u},
    {"constant.COM_PURGE", COM_PURGE, 0x434f0108u},
    {"constant.COM_IMMEDIATE", COM_IMMEDIATE, 0x434f0109u},
    {"constant.COM_SET_EVENTS", COM_SET_EVENTS, 0x434f010au},
    {"constant.COM_WAIT_EVENT", COM_WAIT_EVENT, 0x434f010bu},
    {"constant.COM_SET_CHARS", COM_SET_CHARS, 0x434f010cu},
    {"constant.COM_GET_CHARS", COM_GET_CHARS, 0x434f010du},
    {"sizeof.ciuki_com_chars", sizeof(struct ciuki_com_chars), 24u},
    {"alignof.ciuki_com_chars", _Alignof(struct ciuki_com_chars), 4u},
    {"offsetof.ciuki_com_chars.version", __builtin_offsetof(struct ciuki_com_chars, version), 0u},
    {"offsetof.ciuki_com_chars.size", __builtin_offsetof(struct ciuki_com_chars, size), 4u},
    {"offsetof.ciuki_com_chars.event_char", __builtin_offsetof(struct ciuki_com_chars, event_char), 8u},
    {"offsetof.ciuki_com_chars.xon_char", __builtin_offsetof(struct ciuki_com_chars, xon_char), 12u},
    {"offsetof.ciuki_com_chars.xoff_char", __builtin_offsetof(struct ciuki_com_chars, xoff_char), 16u},
    {"offsetof.ciuki_com_chars.reserved", __builtin_offsetof(struct ciuki_com_chars, reserved), 20u},
    {"constant.CIUKI_COM_PURGE_TXABORT", CIUKI_COM_PURGE_TXABORT, 1u},
    {"constant.CIUKI_COM_PURGE_RXABORT", CIUKI_COM_PURGE_RXABORT, 2u},
    {"constant.CIUKI_COM_PURGE_TXCLEAR", CIUKI_COM_PURGE_TXCLEAR, 4u},
    {"constant.CIUKI_COM_PURGE_RXCLEAR", CIUKI_COM_PURGE_RXCLEAR, 8u},
    {"constant.CIUKI_COM_EV_RXCHAR", CIUKI_COM_EV_RXCHAR, 0x1u},
    {"constant.CIUKI_COM_EV_RXFLAG", CIUKI_COM_EV_RXFLAG, 0x2u},
    {"constant.CIUKI_COM_EV_TXEMPTY", CIUKI_COM_EV_TXEMPTY, 0x4u},
    {"constant.CIUKI_COM_EV_CTS", CIUKI_COM_EV_CTS, 0x8u},
    {"constant.CIUKI_COM_EV_DSR", CIUKI_COM_EV_DSR, 0x10u},
    {"constant.CIUKI_COM_EV_RLSD", CIUKI_COM_EV_RLSD, 0x20u},
    {"constant.CIUKI_COM_EV_BREAK", CIUKI_COM_EV_BREAK, 0x40u},
    {"constant.CIUKI_COM_EV_ERR", CIUKI_COM_EV_ERR, 0x80u},
    {"constant.CIUKI_COM_EV_RING", CIUKI_COM_EV_RING, 0x100u},
    {"constant.CIUKI_COM_EV_RX80FULL", CIUKI_COM_EV_RX80FULL, 0x400u},
    {"constant.CIUKI_COM_EV_ALL", CIUKI_COM_EV_ALL, 0x1fffu},
    {"constant.CIUKI_COM_WAIT_FOREVER", CIUKI_COM_WAIT_FOREVER, 0xffffffffu},
    {"sizeof.ciuki_com_purge", sizeof(struct ciuki_com_purge), 16u},
    {"alignof.ciuki_com_purge", _Alignof(struct ciuki_com_purge), 4u},
    {"offsetof.ciuki_com_purge.version", __builtin_offsetof(struct ciuki_com_purge, version), 0u},
    {"offsetof.ciuki_com_purge.size", __builtin_offsetof(struct ciuki_com_purge, size), 4u},
    {"offsetof.ciuki_com_purge.flags", __builtin_offsetof(struct ciuki_com_purge, flags), 8u},
    {"offsetof.ciuki_com_purge.reserved", __builtin_offsetof(struct ciuki_com_purge, reserved), 12u},
    {"sizeof.ciuki_com_immediate", sizeof(struct ciuki_com_immediate), 16u},
    {"alignof.ciuki_com_immediate", _Alignof(struct ciuki_com_immediate), 4u},
    {"offsetof.ciuki_com_immediate.version", __builtin_offsetof(struct ciuki_com_immediate, version), 0u},
    {"offsetof.ciuki_com_immediate.size", __builtin_offsetof(struct ciuki_com_immediate, size), 4u},
    {"offsetof.ciuki_com_immediate.character", __builtin_offsetof(struct ciuki_com_immediate, character), 8u},
    {"offsetof.ciuki_com_immediate.reserved", __builtin_offsetof(struct ciuki_com_immediate, reserved), 12u},
    {"sizeof.ciuki_com_event", sizeof(struct ciuki_com_event), 24u},
    {"alignof.ciuki_com_event", _Alignof(struct ciuki_com_event), 4u},
    {"offsetof.ciuki_com_event.version", __builtin_offsetof(struct ciuki_com_event, version), 0u},
    {"offsetof.ciuki_com_event.size", __builtin_offsetof(struct ciuki_com_event, size), 4u},
    {"offsetof.ciuki_com_event.mask", __builtin_offsetof(struct ciuki_com_event, mask), 8u},
    {"offsetof.ciuki_com_event.events", __builtin_offsetof(struct ciuki_com_event, events), 12u},
    {"offsetof.ciuki_com_event.timeout_ms", __builtin_offsetof(struct ciuki_com_event, timeout_ms), 16u},
    {"offsetof.ciuki_com_event.epoch", __builtin_offsetof(struct ciuki_com_event, epoch), 20u},
    {"sizeof.ciuki_com_transfer", sizeof(struct ciuki_com_transfer), 40u},
    {"alignof.ciuki_com_transfer", _Alignof(struct ciuki_com_transfer), 4u},
    {"offsetof.ciuki_com_transfer.version", __builtin_offsetof(struct ciuki_com_transfer, version), 0u},
    {"offsetof.ciuki_com_transfer.size", __builtin_offsetof(struct ciuki_com_transfer, size), 4u},
    {"offsetof.ciuki_com_transfer.flags", __builtin_offsetof(struct ciuki_com_transfer, flags), 8u},
    {"offsetof.ciuki_com_transfer.buffer", __builtin_offsetof(struct ciuki_com_transfer, buffer), 12u},
    {"offsetof.ciuki_com_transfer.bytes", __builtin_offsetof(struct ciuki_com_transfer, bytes), 16u},
    {"offsetof.ciuki_com_transfer.timeout_ms", __builtin_offsetof(struct ciuki_com_transfer, timeout_ms), 20u},
    {"offsetof.ciuki_com_transfer.abort", __builtin_offsetof(struct ciuki_com_transfer, abort), 24u},
    {"offsetof.ciuki_com_transfer.cancel", __builtin_offsetof(struct ciuki_com_transfer, cancel), 28u},
    {"offsetof.ciuki_com_transfer.result", __builtin_offsetof(struct ciuki_com_transfer, result), 32u},
    {"offsetof.ciuki_com_transfer.reserved", __builtin_offsetof(struct ciuki_com_transfer, reserved), 36u},
    {"constant.COM_TRANSFER", COM_TRANSFER, 0x434f010eu},
    {"constant.COM_CANCEL", COM_CANCEL, 0x434f010fu},
    {"constant.CIUKI_COM_TRANSFER_WRITE", CIUKI_COM_TRANSFER_WRITE, 1u},
    {"constant.CIUKI_COM_TRANSFER_EPOCHS", CIUKI_COM_TRANSFER_EPOCHS, 2u},
    {"constant.CIUKI_ACCEL_QUERY_SURFACE", CIUKI_ACCEL_QUERY_SURFACE, 13u},
    {"constant.CIUKI_COMMAND_OPERATIONS", CIUKI_COMMAND_OPERATIONS, 14u},
    {"offsetof.ciuki_command_info.native", __builtin_offsetof(struct ciuki_command_info, native), 32u},
    {"offsetof.ciuki_command_info.software", __builtin_offsetof(struct ciuki_command_info, software), 144u},

    {"sizeof.ciuki_batch_surface_info", sizeof(struct ciuki_batch_surface_info), 36u},
    {"alignof.ciuki_batch_surface_info", _Alignof(struct ciuki_batch_surface_info), 4u},
    {"offsetof.ciuki_batch_surface_info.size", __builtin_offsetof(struct ciuki_batch_surface_info, size), 0u},
    {"offsetof.ciuki_batch_surface_info.version", __builtin_offsetof(struct ciuki_batch_surface_info, version), 4u},
    {"offsetof.ciuki_batch_surface_info.generation", __builtin_offsetof(struct ciuki_batch_surface_info, generation), 8u},
    {"offsetof.ciuki_batch_surface_info.surface", __builtin_offsetof(struct ciuki_batch_surface_info, surface), 12u},

    {"constant.CIUKI_ACCEL_BATCH", CIUKI_ACCEL_BATCH, 10u},
    {"constant.CIUKI_ACCEL_FENCE", CIUKI_ACCEL_FENCE, 11u},
    {"constant.CIUKI_ACCEL_CACHE_EPOCH", CIUKI_ACCEL_CACHE_EPOCH, 14u},
    {"constant.CIUKI_ACCEL_VBLANK", CIUKI_ACCEL_VBLANK, 15u},
    {"constant.CIUKI_ACCEL_FLIP", CIUKI_ACCEL_FLIP, 16u},   /* fx-deskaccel round 3: page flip */
    {"constant.CIUKI_ACCEL_REFRESH", CIUKI_ACCEL_REFRESH, 17u},   /* fx-deskaccel round 6: refresh timing */
    {"constant.CIUKI_REFRESH_PERIOD", CIUKI_REFRESH_PERIOD, 0u},
    {"constant.CIUKI_REFRESH_LINES", CIUKI_REFRESH_LINES, 1u},
    {"constant.CIUKI_ACCEL_COPY_MARK", CIUKI_ACCEL_COPY_MARK, 18u},   /* fx-deskmotion2: EXA MarkSync */
    {"constant.CIUKI_ACCEL_WAIT_MARKER", CIUKI_ACCEL_WAIT_MARKER, 19u},   /* fx-deskmotion2: EXA WaitMarker */
    {"constant.CIUKI_ACCEL_CURSOR_ARGB", CIUKI_ACCEL_CURSOR_ARGB, 20u},   /* fx-gamecursor2: colour lease pointer */
    {"constant.CIUKI_CURSOR_ARGB_SHOW", CIUKI_CURSOR_ARGB_SHOW, 1u},
    {"constant.CIUKI_ACCEL_CAP_MARKERS", CIUKI_ACCEL_CAP_MARKERS, 4u},   /* fx-deskmotion2: QUERY answer bit */
    {"constant.CIUKI_ACCEL_CAP_OFFSCREEN_WC", CIUKI_ACCEL_CAP_OFFSCREEN_WC, 8u},   /* fx-animfluid round 4: QUERY answer bit */
    {"constant.CIUKI_ACCEL_QUERY_COMMANDS", CIUKI_ACCEL_QUERY_COMMANDS, 12u},
    {"constant.CIUKI_BATCH_VERSION", CIUKI_BATCH_VERSION, 1u},
    {"constant.CIUKI_BATCH_MAGIC", CIUKI_BATCH_MAGIC, 826426435u},
    {"constant.CIUKI_BATCH_MAX_BYTES", CIUKI_BATCH_MAX_BYTES, 1048576u},
    {"constant.CIUKI_BATCH_MAX_RECORDS", CIUKI_BATCH_MAX_RECORDS, 64u},
    {"constant.CIUKI_BATCH_MAX_TARGETS", CIUKI_BATCH_MAX_TARGETS, 128u},
    {"constant.CIUKI_BATCH_MAX_CLIPS", CIUKI_BATCH_MAX_CLIPS, 16u},
    {"constant.CIUKI_BATCH_MAX_FENCES", CIUKI_BATCH_MAX_FENCES, 64u},
    {"constant.CIUKI_BATCH_MAX_DIMENSION", CIUKI_BATCH_MAX_DIMENSION, 16384u},
    {"constant.CIUKI_BATCH_MAX_COORDINATE", CIUKI_BATCH_MAX_COORDINATE, 1048576u},
    {"constant.CIUKI_BATCH_MAX_SAMPLES", CIUKI_BATCH_MAX_SAMPLES, 4194304u},
    {"constant.CIUKI_BATCH_MAX_EXTENT", CIUKI_BATCH_MAX_EXTENT, 67108864u},
    {"constant.CIUKI_TARGET_SCANOUT", CIUKI_TARGET_SCANOUT, 1u},
    {"constant.CIUKI_TARGET_VIDEO", CIUKI_TARGET_VIDEO, 2u},
    {"constant.CIUKI_TARGET_SYSTEM", CIUKI_TARGET_SYSTEM, 3u},
    {"constant.CIUKI_CMD_TRANSPARENT_BG", CIUKI_CMD_TRANSPARENT_BG, 1u},
    {"constant.CIUKI_CMD_SHOW", CIUKI_CMD_SHOW, 2u},
    {"constant.CIUKI_FILTER_NEAREST", CIUKI_FILTER_NEAREST, 0u},
    {"constant.CIUKI_FILTER_NEAREST_EDGE", CIUKI_FILTER_NEAREST_EDGE, 2u},
    {"constant.CIUKI_FILTER_BILINEAR", CIUKI_FILTER_BILINEAR, 1u},
    {"constant.CIUKI_FENCE_REFUSED", CIUKI_FENCE_REFUSED, 0u},
    {"constant.CIUKI_FENCE_RUNNING", CIUKI_FENCE_RUNNING, 1u},
    {"constant.CIUKI_FENCE_SUCCEEDED", CIUKI_FENCE_SUCCEEDED, 2u},
    {"constant.CIUKI_FENCE_STOPPED", CIUKI_FENCE_STOPPED, 3u},
    {"constant.CIUKI_FENCE_RECOVERING", CIUKI_FENCE_RECOVERING, 4u},
    {"constant.CIUKI_FENCE_PARTIAL_DIRTY", CIUKI_FENCE_PARTIAL_DIRTY, 1u},
    {"constant.CIUKI_FENCE_CPU_SAFE", CIUKI_FENCE_CPU_SAFE, 2u},
    {"constant.CIUKI_FENCE_CANCEL_REQUESTED", CIUKI_FENCE_CANCEL_REQUESTED, 4u},
    {"constant.CIUKI_FENCE_STATUS", CIUKI_FENCE_STATUS, 1u},
    {"constant.CIUKI_FENCE_WAIT", CIUKI_FENCE_WAIT, 2u},
    {"constant.CIUKI_FENCE_CANCEL", CIUKI_FENCE_CANCEL, 3u},
    {"constant.CIUKI_FENCE_RELEASE", CIUKI_FENCE_RELEASE, 4u},
    {"constant.CIUKI_CAP_BATCH", CIUKI_CAP_BATCH, 4u},
    {"constant.CIUKI_CAP_MONO", CIUKI_CAP_MONO, 8u},
    {"constant.CIUKI_CAP_INVERT", CIUKI_CAP_INVERT, 16u},
    {"constant.CIUKI_CAP_KEYED", CIUKI_CAP_KEYED, 32u},
    {"constant.CIUKI_CAP_SCALED", CIUKI_CAP_SCALED, 64u},
    {"constant.CIUKI_CAP_STRETCH", CIUKI_CAP_STRETCH, 1024u},
    {"constant.CIUKI_CAP_BILINEAR", CIUKI_CAP_BILINEAR, 128u},
    {"constant.CIUKI_CAP_LINE", CIUKI_CAP_LINE, 256u},
    {"constant.CIUKI_CAP_CURSOR_ARGB", CIUKI_CAP_CURSOR_ARGB, 512u},
    {"constant.CIUKI_SURFACE_BATCH_RGB565", CIUKI_SURFACE_BATCH_RGB565, 2u},
    {"constant.CIUKI_SURFACE_BATCH_BGR888", CIUKI_SURFACE_BATCH_BGR888, 3u},
    {"constant.CIUKI_SURFACE_BATCH_XRGB8888", CIUKI_SURFACE_BATCH_XRGB8888, 4u},
    {"constant.CIUKI_CMD_FILL", CIUKI_CMD_FILL, 1u},
    {"constant.CIUKI_CMD_COPY", CIUKI_CMD_COPY, 2u},
    {"constant.CIUKI_CMD_PATTERN", CIUKI_CMD_PATTERN, 3u},
    {"constant.CIUKI_CMD_WRITE", CIUKI_CMD_WRITE, 4u},
    {"constant.CIUKI_CMD_MONO", CIUKI_CMD_MONO, 5u},
    {"constant.CIUKI_CMD_INVERT", CIUKI_CMD_INVERT, 6u},
    {"constant.CIUKI_CMD_KEYED", CIUKI_CMD_KEYED, 7u},
    {"constant.CIUKI_CMD_SCALED", CIUKI_CMD_SCALED, 8u},
    {"constant.CIUKI_CMD_LINE", CIUKI_CMD_LINE, 9u},
    {"constant.CIUKI_CMD_SYNC", CIUKI_CMD_SYNC, 10u},
    {"constant.CIUKI_CMD_CURSOR_MONO_SET", CIUKI_CMD_CURSOR_MONO_SET, 11u},
    {"constant.CIUKI_CMD_CURSOR_ARGB_SET", CIUKI_CMD_CURSOR_ARGB_SET, 12u},
    {"constant.CIUKI_CMD_CURSOR_MOVE", CIUKI_CMD_CURSOR_MOVE, 13u},
    {"constant.CIUKI_CMD_CURSOR_SHOW", CIUKI_CMD_CURSOR_SHOW, 14u},
    {"sizeof.ciuki_batch_submit", sizeof(struct ciuki_batch_submit), 32u},
    {"alignof.ciuki_batch_submit", _Alignof(struct ciuki_batch_submit), 4u},
    {"offsetof.ciuki_batch_submit.size", __builtin_offsetof(struct ciuki_batch_submit, size), 0u},
    {"offsetof.ciuki_batch_submit.version", __builtin_offsetof(struct ciuki_batch_submit, version), 4u},
    {"offsetof.ciuki_batch_submit.flags", __builtin_offsetof(struct ciuki_batch_submit, flags), 6u},
    {"offsetof.ciuki_batch_submit.input_address", __builtin_offsetof(struct ciuki_batch_submit, input_address), 8u},
    {"offsetof.ciuki_batch_submit.input_bytes", __builtin_offsetof(struct ciuki_batch_submit, input_bytes), 12u},
    {"offsetof.ciuki_batch_submit.reply_address", __builtin_offsetof(struct ciuki_batch_submit, reply_address), 16u},
    {"offsetof.ciuki_batch_submit.reply_bytes", __builtin_offsetof(struct ciuki_batch_submit, reply_bytes), 20u},
    {"offsetof.ciuki_batch_submit.reserved", __builtin_offsetof(struct ciuki_batch_submit, reserved), 24u},
    {"sizeof.ciuki_batch_header", sizeof(struct ciuki_batch_header), 64u},
    {"alignof.ciuki_batch_header", _Alignof(struct ciuki_batch_header), 4u},
    {"offsetof.ciuki_batch_header.magic", __builtin_offsetof(struct ciuki_batch_header, magic), 0u},
    {"offsetof.ciuki_batch_header.version", __builtin_offsetof(struct ciuki_batch_header, version), 4u},
    {"offsetof.ciuki_batch_header.header_bytes", __builtin_offsetof(struct ciuki_batch_header, header_bytes), 6u},
    {"offsetof.ciuki_batch_header.total_bytes", __builtin_offsetof(struct ciuki_batch_header, total_bytes), 8u},
    {"offsetof.ciuki_batch_header.record_count", __builtin_offsetof(struct ciuki_batch_header, record_count), 12u},
    {"offsetof.ciuki_batch_header.records_offset", __builtin_offsetof(struct ciuki_batch_header, records_offset), 16u},
    {"offsetof.ciuki_batch_header.targets_offset", __builtin_offsetof(struct ciuki_batch_header, targets_offset), 20u},
    {"offsetof.ciuki_batch_header.target_count", __builtin_offsetof(struct ciuki_batch_header, target_count), 24u},
    {"offsetof.ciuki_batch_header.payload_offset", __builtin_offsetof(struct ciuki_batch_header, payload_offset), 28u},
    {"offsetof.ciuki_batch_header.payload_bytes", __builtin_offsetof(struct ciuki_batch_header, payload_bytes), 32u},
    {"offsetof.ciuki_batch_header.flags", __builtin_offsetof(struct ciuki_batch_header, flags), 36u},
    {"offsetof.ciuki_batch_header.generation", __builtin_offsetof(struct ciuki_batch_header, generation), 40u},
    {"offsetof.ciuki_batch_header.reserved", __builtin_offsetof(struct ciuki_batch_header, reserved), 44u},
    {"sizeof.ciuki_batch_target", sizeof(struct ciuki_batch_target), 32u},
    {"alignof.ciuki_batch_target", _Alignof(struct ciuki_batch_target), 4u},
    {"offsetof.ciuki_batch_target.kind", __builtin_offsetof(struct ciuki_batch_target, kind), 0u},
    {"offsetof.ciuki_batch_target.handle", __builtin_offsetof(struct ciuki_batch_target, handle), 4u},
    {"offsetof.ciuki_batch_target.generation", __builtin_offsetof(struct ciuki_batch_target, generation), 8u},
    {"offsetof.ciuki_batch_target.flags", __builtin_offsetof(struct ciuki_batch_target, flags), 12u},
    {"offsetof.ciuki_batch_target.reserved", __builtin_offsetof(struct ciuki_batch_target, reserved), 16u},
    {"sizeof.ciuki_batch_clip", sizeof(struct ciuki_batch_clip), 16u},
    {"alignof.ciuki_batch_clip", _Alignof(struct ciuki_batch_clip), 4u},
    {"offsetof.ciuki_batch_clip.x", __builtin_offsetof(struct ciuki_batch_clip, x), 0u},
    {"offsetof.ciuki_batch_clip.y", __builtin_offsetof(struct ciuki_batch_clip, y), 4u},
    {"offsetof.ciuki_batch_clip.width", __builtin_offsetof(struct ciuki_batch_clip, width), 8u},
    {"offsetof.ciuki_batch_clip.height", __builtin_offsetof(struct ciuki_batch_clip, height), 12u},
    {"sizeof.ciuki_batch_record", sizeof(struct ciuki_batch_record), 128u},
    {"alignof.ciuki_batch_record", _Alignof(struct ciuki_batch_record), 4u},
    {"offsetof.ciuki_batch_record.opcode", __builtin_offsetof(struct ciuki_batch_record, opcode), 0u},
    {"offsetof.ciuki_batch_record.flags", __builtin_offsetof(struct ciuki_batch_record, flags), 2u},
    {"offsetof.ciuki_batch_record.record_bytes", __builtin_offsetof(struct ciuki_batch_record, record_bytes), 4u},
    {"offsetof.ciuki_batch_record.dst", __builtin_offsetof(struct ciuki_batch_record, dst), 8u},
    {"offsetof.ciuki_batch_record.src", __builtin_offsetof(struct ciuki_batch_record, src), 12u},
    {"offsetof.ciuki_batch_record.dx", __builtin_offsetof(struct ciuki_batch_record, dx), 16u},
    {"offsetof.ciuki_batch_record.dy", __builtin_offsetof(struct ciuki_batch_record, dy), 20u},
    {"offsetof.ciuki_batch_record.dw", __builtin_offsetof(struct ciuki_batch_record, dw), 24u},
    {"offsetof.ciuki_batch_record.dh", __builtin_offsetof(struct ciuki_batch_record, dh), 28u},
    {"offsetof.ciuki_batch_record.sx", __builtin_offsetof(struct ciuki_batch_record, sx), 32u},
    {"offsetof.ciuki_batch_record.sy", __builtin_offsetof(struct ciuki_batch_record, sy), 36u},
    {"offsetof.ciuki_batch_record.sw", __builtin_offsetof(struct ciuki_batch_record, sw), 40u},
    {"offsetof.ciuki_batch_record.sh", __builtin_offsetof(struct ciuki_batch_record, sh), 44u},
    {"offsetof.ciuki_batch_record.foreground", __builtin_offsetof(struct ciuki_batch_record, foreground), 48u},
    {"offsetof.ciuki_batch_record.background", __builtin_offsetof(struct ciuki_batch_record, background), 52u},
    {"offsetof.ciuki_batch_record.key", __builtin_offsetof(struct ciuki_batch_record, key), 56u},
    {"offsetof.ciuki_batch_record.filter", __builtin_offsetof(struct ciuki_batch_record, filter), 60u},
    {"offsetof.ciuki_batch_record.clip_offset", __builtin_offsetof(struct ciuki_batch_record, clip_offset), 64u},
    {"offsetof.ciuki_batch_record.clip_count", __builtin_offsetof(struct ciuki_batch_record, clip_count), 68u},
    {"offsetof.ciuki_batch_record.data_offset", __builtin_offsetof(struct ciuki_batch_record, data_offset), 72u},
    {"offsetof.ciuki_batch_record.data_bytes", __builtin_offsetof(struct ciuki_batch_record, data_bytes), 76u},
    {"offsetof.ciuki_batch_record.stride", __builtin_offsetof(struct ciuki_batch_record, stride), 80u},
    {"offsetof.ciuki_batch_record.origin_x", __builtin_offsetof(struct ciuki_batch_record, origin_x), 84u},
    {"offsetof.ciuki_batch_record.origin_y", __builtin_offsetof(struct ciuki_batch_record, origin_y), 88u},
    {"offsetof.ciuki_batch_record.reserved0", __builtin_offsetof(struct ciuki_batch_record, reserved0), 92u},
    {"offsetof.ciuki_batch_record.pattern", __builtin_offsetof(struct ciuki_batch_record, pattern), 96u},
    {"offsetof.ciuki_batch_record.reserved", __builtin_offsetof(struct ciuki_batch_record, reserved), 104u},
    {"sizeof.ciuki_batch_reply", sizeof(struct ciuki_batch_reply), 64u},
    {"alignof.ciuki_batch_reply", _Alignof(struct ciuki_batch_reply), 4u},
    {"offsetof.ciuki_batch_reply.size", __builtin_offsetof(struct ciuki_batch_reply, size), 0u},
    {"offsetof.ciuki_batch_reply.version", __builtin_offsetof(struct ciuki_batch_reply, version), 4u},
    {"offsetof.ciuki_batch_reply.state", __builtin_offsetof(struct ciuki_batch_reply, state), 6u},
    {"offsetof.ciuki_batch_reply.fence", __builtin_offsetof(struct ciuki_batch_reply, fence), 8u},
    {"offsetof.ciuki_batch_reply.completed", __builtin_offsetof(struct ciuki_batch_reply, completed), 16u},
    {"offsetof.ciuki_batch_reply.first_uncompleted", __builtin_offsetof(struct ciuki_batch_reply, first_uncompleted), 20u},
    {"offsetof.ciuki_batch_reply.error", __builtin_offsetof(struct ciuki_batch_reply, error), 24u},
    {"offsetof.ciuki_batch_reply.flags", __builtin_offsetof(struct ciuki_batch_reply, flags), 28u},
    {"offsetof.ciuki_batch_reply.admitted", __builtin_offsetof(struct ciuki_batch_reply, admitted), 32u},
    {"offsetof.ciuki_batch_reply.generation", __builtin_offsetof(struct ciuki_batch_reply, generation), 36u},
    {"offsetof.ciuki_batch_reply.reserved", __builtin_offsetof(struct ciuki_batch_reply, reserved), 40u},
    {"sizeof.ciuki_fence_control", sizeof(struct ciuki_fence_control), 32u},
    {"alignof.ciuki_fence_control", _Alignof(struct ciuki_fence_control), 4u},
    {"offsetof.ciuki_fence_control.size", __builtin_offsetof(struct ciuki_fence_control, size), 0u},
    {"offsetof.ciuki_fence_control.version", __builtin_offsetof(struct ciuki_fence_control, version), 4u},
    {"offsetof.ciuki_fence_control.action", __builtin_offsetof(struct ciuki_fence_control, action), 6u},
    {"offsetof.ciuki_fence_control.fence", __builtin_offsetof(struct ciuki_fence_control, fence), 8u},
    {"offsetof.ciuki_fence_control.timeout_ms", __builtin_offsetof(struct ciuki_fence_control, timeout_ms), 16u},
    {"offsetof.ciuki_fence_control.reply_address", __builtin_offsetof(struct ciuki_fence_control, reply_address), 20u},
    {"offsetof.ciuki_fence_control.reply_bytes", __builtin_offsetof(struct ciuki_fence_control, reply_bytes), 24u},
    {"offsetof.ciuki_fence_control.reserved", __builtin_offsetof(struct ciuki_fence_control, reserved), 28u},
    {"sizeof.ciuki_command_info", sizeof(struct ciuki_command_info), 256u},
    {"alignof.ciuki_command_info", _Alignof(struct ciuki_command_info), 4u},
    {"offsetof.ciuki_command_info.size", __builtin_offsetof(struct ciuki_command_info, size), 0u},
    {"offsetof.ciuki_command_info.version", __builtin_offsetof(struct ciuki_command_info, version), 4u},
    {"offsetof.ciuki_command_info.software_commands", __builtin_offsetof(struct ciuki_command_info, software_commands), 8u},
    {"offsetof.ciuki_command_info.native_commands", __builtin_offsetof(struct ciuki_command_info, native_commands), 12u},
    {"offsetof.ciuki_command_info.capabilities", __builtin_offsetof(struct ciuki_command_info, capabilities), 16u},
    {"offsetof.ciuki_command_info.cursor_width", __builtin_offsetof(struct ciuki_command_info, cursor_width), 20u},
    {"offsetof.ciuki_command_info.cursor_height", __builtin_offsetof(struct ciuki_command_info, cursor_height), 24u},
    {"offsetof.ciuki_command_info.reserved", __builtin_offsetof(struct ciuki_command_info, reserved), 28u},

    {"constant.CIUKI_SETUP_NET_QUERY", CIUKI_SETUP_NET_QUERY, 1398013956u},
    {"sizeof.ciuki_setup_net_identity", sizeof(struct ciuki_setup_net_identity), 16u},
    {"alignof.ciuki_setup_net_identity", _Alignof(struct ciuki_setup_net_identity), 4u},
    {"offsetof.ciuki_setup_net_identity.vendor", __builtin_offsetof(struct ciuki_setup_net_identity,vendor), 0u},
    {"offsetof.ciuki_setup_net_identity.device", __builtin_offsetof(struct ciuki_setup_net_identity,device), 4u},
    {"offsetof.ciuki_setup_net_identity.mac", __builtin_offsetof(struct ciuki_setup_net_identity,mac), 8u},
    {"offsetof.ciuki_setup_net_identity.reserved", __builtin_offsetof(struct ciuki_setup_net_identity,reserved), 14u},
    {"sizeof.ciuki_setup_net", sizeof(struct ciuki_setup_net), 48u},
    {"alignof.ciuki_setup_net", _Alignof(struct ciuki_setup_net), 4u},
    {"offsetof.ciuki_setup_net.version", __builtin_offsetof(struct ciuki_setup_net,version), 0u},
    {"offsetof.ciuki_setup_net.size", __builtin_offsetof(struct ciuki_setup_net,size), 4u},
    {"offsetof.ciuki_setup_net.count", __builtin_offsetof(struct ciuki_setup_net,count), 8u},
    {"offsetof.ciuki_setup_net.reserved", __builtin_offsetof(struct ciuki_setup_net,reserved), 12u},
    {"offsetof.ciuki_setup_net.identity", __builtin_offsetof(struct ciuki_setup_net,identity), 16u},
    {"constant.CIUKI_SETUP_FAT_VERSION", CIUKI_SETUP_FAT_VERSION, 1u},
    {"constant.CIUKI_SETUP_FAT_QUERY", CIUKI_SETUP_FAT_QUERY, 1398013953u},
    {"constant.CIUKI_SETUP_FAT_ATTRIB", CIUKI_SETUP_FAT_ATTRIB, 1398013954u},
    {"constant.CIUKI_SETUP_FAT_CREATE", CIUKI_SETUP_FAT_CREATE, 1398013960u},
    {"constant.CIUKI_SETUP_FAT_VERIFY_ALIAS", CIUKI_SETUP_FAT_VERIFY_ALIAS, 1398013961u},
    {"constant.CIUKI_SETUP_CLOCK_SET", CIUKI_SETUP_CLOCK_SET, 1398013955u},
    {"constant.CIUKI_SETUP_INDEX_NONE", CIUKI_SETUP_INDEX_NONE, 4294967295u},
    {"sizeof.ciuki_net_config", sizeof(struct ciuki_net_config), 232u},
    {"alignof.ciuki_net_config", _Alignof(struct ciuki_net_config), 4u},
    {"offsetof.ciuki_net_config.enabled", __builtin_offsetof(struct ciuki_net_config,enabled), 0u},
    {"offsetof.ciuki_net_config.dhcp", __builtin_offsetof(struct ciuki_net_config,dhcp), 4u},
    {"offsetof.ciuki_net_config.speed", __builtin_offsetof(struct ciuki_net_config,speed), 8u},
    {"offsetof.ciuki_net_config.duplex", __builtin_offsetof(struct ciuki_net_config,duplex), 12u},
    {"offsetof.ciuki_net_config.address", __builtin_offsetof(struct ciuki_net_config,address), 16u},
    {"offsetof.ciuki_net_config.mask", __builtin_offsetof(struct ciuki_net_config,mask), 20u},
    {"offsetof.ciuki_net_config.gateway", __builtin_offsetof(struct ciuki_net_config,gateway), 24u},
    {"offsetof.ciuki_net_config.dns", __builtin_offsetof(struct ciuki_net_config,dns), 28u},
    {"offsetof.ciuki_net_config.hostname", __builtin_offsetof(struct ciuki_net_config,hostname), 40u},
    {"offsetof.ciuki_net_config.domain", __builtin_offsetof(struct ciuki_net_config,domain), 104u},
    {"sizeof.ciuki_setup_fat", sizeof(struct ciuki_setup_fat), 348u},
    {"alignof.ciuki_setup_fat", _Alignof(struct ciuki_setup_fat), 4u},
    {"offsetof.ciuki_setup_fat.version", __builtin_offsetof(struct ciuki_setup_fat,version), 0u},
    {"offsetof.ciuki_setup_fat.size", __builtin_offsetof(struct ciuki_setup_fat,size), 4u},
    {"offsetof.ciuki_setup_fat.mount_generation", __builtin_offsetof(struct ciuki_setup_fat,mount_generation), 8u},
    {"offsetof.ciuki_setup_fat.attributes", __builtin_offsetof(struct ciuki_setup_fat,attributes), 12u},
    {"offsetof.ciuki_setup_fat.cluster_index", __builtin_offsetof(struct ciuki_setup_fat,cluster_index), 16u},
    {"offsetof.ciuki_setup_fat.cluster_sectors", __builtin_offsetof(struct ciuki_setup_fat,cluster_sectors), 20u},
    {"offsetof.ciuki_setup_fat.file_size", __builtin_offsetof(struct ciuki_setup_fat,file_size), 24u},
    {"offsetof.ciuki_setup_fat.chain_generation", __builtin_offsetof(struct ciuki_setup_fat,chain_generation), 32u},
    {"offsetof.ciuki_setup_fat.lba", __builtin_offsetof(struct ciuki_setup_fat,lba), 40u},
    {"offsetof.ciuki_setup_fat.name", __builtin_offsetof(struct ciuki_setup_fat,name), 48u},
    {"offsetof.ciuki_setup_fat.alias", __builtin_offsetof(struct ciuki_setup_fat,alias), 308u},
    {"sizeof.ciuki_setup_clock", sizeof(struct ciuki_setup_clock), 24u},
    {"alignof.ciuki_setup_clock", _Alignof(struct ciuki_setup_clock), 4u},
    {"offsetof.ciuki_setup_clock.version", __builtin_offsetof(struct ciuki_setup_clock,version), 0u},
    {"offsetof.ciuki_setup_clock.size", __builtin_offsetof(struct ciuki_setup_clock,size), 4u},
    {"offsetof.ciuki_setup_clock.seconds", __builtin_offsetof(struct ciuki_setup_clock,seconds), 8u},
    {"offsetof.ciuki_setup_clock.offset_minutes", __builtin_offsetof(struct ciuki_setup_clock,offset_minutes), 16u},
    {"offsetof.ciuki_setup_clock.rtc_local", __builtin_offsetof(struct ciuki_setup_clock,rtc_local), 20u},
    {"sizeof.ciuki_time_zone", sizeof(struct ciuki_time_zone), 208u},
    {"alignof.ciuki_time_zone", _Alignof(struct ciuki_time_zone), 4u},
    {"offsetof.ciuki_time_zone.version", __builtin_offsetof(struct ciuki_time_zone,version), 0u},
    {"offsetof.ciuki_time_zone.size", __builtin_offsetof(struct ciuki_time_zone,size), 4u},
    {"offsetof.ciuki_time_zone.operation", __builtin_offsetof(struct ciuki_time_zone,operation), 8u},
    {"offsetof.ciuki_time_zone.flags", __builtin_offsetof(struct ciuki_time_zone,flags), 12u},
    {"offsetof.ciuki_time_zone.utc_seconds", __builtin_offsetof(struct ciuki_time_zone,utc_seconds), 16u},
    {"offsetof.ciuki_time_zone.local_seconds", __builtin_offsetof(struct ciuki_time_zone,local_seconds), 24u},
    {"offsetof.ciuki_time_zone.milliseconds", __builtin_offsetof(struct ciuki_time_zone,milliseconds), 32u},
    {"offsetof.ciuki_time_zone.offset_minutes", __builtin_offsetof(struct ciuki_time_zone,offset_minutes), 36u},
    {"offsetof.ciuki_time_zone.standard_minutes", __builtin_offsetof(struct ciuki_time_zone,standard_minutes), 40u},
    {"offsetof.ciuki_time_zone.daylight_minutes", __builtin_offsetof(struct ciuki_time_zone,daylight_minutes), 44u},
    {"offsetof.ciuki_time_zone.rtc_bias_minutes", __builtin_offsetof(struct ciuki_time_zone,rtc_bias_minutes), 48u},
    {"offsetof.ciuki_time_zone.generation", __builtin_offsetof(struct ciuki_time_zone,generation), 52u},
    {"offsetof.ciuki_time_zone.next_change", __builtin_offsetof(struct ciuki_time_zone,next_change), 56u},
    {"offsetof.ciuki_time_zone.zone", __builtin_offsetof(struct ciuki_time_zone,zone), 64u},
    {"offsetof.ciuki_time_zone.rule", __builtin_offsetof(struct ciuki_time_zone,rule), 112u},
    {"offsetof.ciuki_time_zone.standard_name", __builtin_offsetof(struct ciuki_time_zone,standard_name), 176u},
    {"offsetof.ciuki_time_zone.daylight_name", __builtin_offsetof(struct ciuki_time_zone,daylight_name), 192u},
    {"offsetof.ciuki_sntp.version", __builtin_offsetof(struct ciuki_sntp,version), 0u},
    {"offsetof.ciuki_sntp.size", __builtin_offsetof(struct ciuki_sntp,size), 4u},
    {"offsetof.ciuki_sntp.operation", __builtin_offsetof(struct ciuki_sntp,operation), 8u},
    {"offsetof.ciuki_sntp.flags", __builtin_offsetof(struct ciuki_sntp,flags), 12u},
    {"offsetof.ciuki_sntp.result", __builtin_offsetof(struct ciuki_sntp,result), 16u},
    {"offsetof.ciuki_sntp.error", __builtin_offsetof(struct ciuki_sntp,error), 20u},
    {"offsetof.ciuki_sntp.offset_ms", __builtin_offsetof(struct ciuki_sntp,offset_ms), 24u},
    {"offsetof.ciuki_sntp.last_utc", __builtin_offsetof(struct ciuki_sntp,last_utc), 32u},
    {"offsetof.ciuki_sntp.next_poll_ms", __builtin_offsetof(struct ciuki_sntp,next_poll_ms), 40u},
    {"offsetof.ciuki_sntp.server", __builtin_offsetof(struct ciuki_sntp,server), 48u},
    {"sizeof.ciuki_sntp", sizeof(struct ciuki_sntp), 176u},
    {"alignof.ciuki_sntp", _Alignof(struct ciuki_sntp), 4u},
    {"constant.CIUKI_SNTP_VERSION", CIUKI_SNTP_VERSION, 1u},
    {"constant.CIUKI_SNTP_GET", CIUKI_SNTP_GET, 0u},
    {"constant.CIUKI_SNTP_SET", CIUKI_SNTP_SET, 1u},
    {"constant.CIUKI_SNTP_UPDATE", CIUKI_SNTP_UPDATE, 2u},
    {"constant.CIUKI_SNTP_ENABLED", CIUKI_SNTP_ENABLED, 1u},
    {"constant.CIUKI_SNTP_AUTHORITY", CIUKI_SNTP_AUTHORITY, 2u},
    {"constant.CIUKI_SNTP_NETWORK", CIUKI_SNTP_NETWORK, 4u},
    {"constant.CIUKI_SNTP_PENDING", CIUKI_SNTP_PENDING, 8u},
    {"constant.CIUKI_SNTP_IDLE", CIUKI_SNTP_IDLE, 0u},
    {"constant.CIUKI_SNTP_WAITING", CIUKI_SNTP_WAITING, 1u},
    {"constant.CIUKI_SNTP_SLEW", CIUKI_SNTP_SLEW, 2u},
    {"constant.CIUKI_SNTP_STEP", CIUKI_SNTP_STEP, 3u},
    {"constant.CIUKI_SNTP_KOD", CIUKI_SNTP_KOD, 4u},
    {"constant.CIUKI_SNTP_TIMEOUT", CIUKI_SNTP_TIMEOUT, 5u},
    {"constant.CIUKI_SNTP_INVALID", CIUKI_SNTP_INVALID, 6u},
    {"constant.CIUKI_SNTP_DNS", CIUKI_SNTP_DNS, 7u},
    {"constant.CIUKI_SNTP_IO", CIUKI_SNTP_IO, 8u},
    {"constant.CIUKI_SNTP_SERVER_MAX", CIUKI_SNTP_SERVER_MAX, 128u},
    {"constant.CIUKI_TIME_VERSION", CIUKI_TIME_VERSION, 1u},
    {"constant.CIUKI_TIME_GET", CIUKI_TIME_GET, 0u},
    {"constant.CIUKI_TIME_SET_ZONE", CIUKI_TIME_SET_ZONE, 1u},
    {"constant.CIUKI_TIME_SET_LOCAL", CIUKI_TIME_SET_LOCAL, 2u},
    {"constant.CIUKI_TIME_SET_UTC", CIUKI_TIME_SET_UTC, 3u},
    {"constant.CIUKI_TIME_ACKNOWLEDGE", CIUKI_TIME_ACKNOWLEDGE, 4u},
    {"constant.CIUKI_TIME_AUTO_DST", CIUKI_TIME_AUTO_DST, 1u},
    {"constant.CIUKI_TIME_RTC_LOCAL", CIUKI_TIME_RTC_LOCAL, 2u},
    {"constant.CIUKI_TIME_DAYLIGHT", CIUKI_TIME_DAYLIGHT, 4u},
    {"constant.CIUKI_TIME_ADJUSTED", CIUKI_TIME_ADJUSTED, 8u},
    {"constant.CIUKI_TIME_AUTHORITY", CIUKI_TIME_AUTHORITY, 16u},
    {"constant.CIUKI_TIME_RTC_UNSET", CIUKI_TIME_RTC_UNSET, 32u},
    {"constant.CIUKI_TIME_ZONE_MAX", CIUKI_TIME_ZONE_MAX, 48u},
    {"constant.CIUKI_TIME_RULE_MAX", CIUKI_TIME_RULE_MAX, 64u},
    {"constant.CIUKI_TIME_NAME_MAX", CIUKI_TIME_NAME_MAX, 16u},
    {"constant.EPROTO", EPROTO, 71u},
    {"constant.ENOTSOCK", ENOTSOCK, 88u},
    {"constant.EDESTADDRREQ", EDESTADDRREQ, 89u},
    {"constant.EPROTOTYPE", EPROTOTYPE, 91u},
    {"constant.ENOPROTOOPT", ENOPROTOOPT, 92u},
    {"constant.EPROTONOSUPPORT", EPROTONOSUPPORT, 93u},
    {"constant.ESOCKTNOSUPPORT", ESOCKTNOSUPPORT, 94u},
    {"constant.EAFNOSUPPORT", EAFNOSUPPORT, 97u},
    {"constant.EADDRINUSE", EADDRINUSE, 98u},
    {"constant.EADDRNOTAVAIL", EADDRNOTAVAIL, 99u},
    {"constant.ENETDOWN", ENETDOWN, 100u},
    {"constant.ENETUNREACH", ENETUNREACH, 101u},
    {"constant.ECONNABORTED", ECONNABORTED, 103u},
    {"constant.ECONNRESET", ECONNRESET, 104u},
    {"constant.ENOBUFS", ENOBUFS, 105u},
    {"constant.EISCONN", EISCONN, 106u},
    {"constant.ENOTCONN", ENOTCONN, 107u},
    {"constant.ECONNREFUSED", ECONNREFUSED, 111u},
    {"constant.EHOSTUNREACH", EHOSTUNREACH, 113u},
    {"constant.EALREADY", EALREADY, 114u},
    {"constant.EINPROGRESS", EINPROGRESS, 115u},
    {"constant.CIUKI_EPROTO", CIUKI_EPROTO, 71u},
    {"constant.CIUKI_ENOTSOCK", CIUKI_ENOTSOCK, 88u},
    {"constant.CIUKI_EDESTADDRREQ", CIUKI_EDESTADDRREQ, 89u},
    {"constant.CIUKI_EPROTOTYPE", CIUKI_EPROTOTYPE, 91u},
    {"constant.CIUKI_ENOPROTOOPT", CIUKI_ENOPROTOOPT, 92u},
    {"constant.CIUKI_EPROTONOSUPPORT", CIUKI_EPROTONOSUPPORT, 93u},
    {"constant.CIUKI_ESOCKTNOSUPPORT", CIUKI_ESOCKTNOSUPPORT, 94u},
    {"constant.CIUKI_EAFNOSUPPORT", CIUKI_EAFNOSUPPORT, 97u},
    {"constant.CIUKI_EADDRINUSE", CIUKI_EADDRINUSE, 98u},
    {"constant.CIUKI_EADDRNOTAVAIL", CIUKI_EADDRNOTAVAIL, 99u},
    {"constant.CIUKI_ENETDOWN", CIUKI_ENETDOWN, 100u},
    {"constant.CIUKI_ENETUNREACH", CIUKI_ENETUNREACH, 101u},
    {"constant.CIUKI_ECONNABORTED", CIUKI_ECONNABORTED, 103u},
    {"constant.CIUKI_ECONNRESET", CIUKI_ECONNRESET, 104u},
    {"constant.CIUKI_ENOBUFS", CIUKI_ENOBUFS, 105u},
    {"constant.CIUKI_EISCONN", CIUKI_EISCONN, 106u},
    {"constant.CIUKI_ENOTCONN", CIUKI_ENOTCONN, 107u},
    {"constant.CIUKI_ECONNREFUSED", CIUKI_ECONNREFUSED, 111u},
    {"constant.CIUKI_EHOSTUNREACH", CIUKI_EHOSTUNREACH, 113u},
    {"constant.CIUKI_EALREADY", CIUKI_EALREADY, 114u},
    {"constant.CIUKI_EINPROGRESS", CIUKI_EINPROGRESS, 115u},
    {"constant.AF_UNSPEC", AF_UNSPEC, 0u},
    {"constant.AF_INET", AF_INET, 2u},
    {"constant.AF_IPX", AF_IPX, 6u},
    {"constant.SOCK_SEQPACKET", SOCK_SEQPACKET, 5u},
    {"constant.NSPROTO_IPX", NSPROTO_IPX, 1000u},
    {"constant.NSPROTO_SPX", NSPROTO_SPX, 1256u},
    {"constant.NSPROTO_SPXII", NSPROTO_SPXII, 1257u},
    {"constant.SO_LINGER", SO_LINGER, 13u},
    {"constant.SO_SNDBUF", SO_SNDBUF, 7u},
    {"constant.SO_RCVBUF", SO_RCVBUF, 8u},
    {"constant.SO_KEEPALIVE", SO_KEEPALIVE, 9u},
    {"constant.SO_TX_BYTES", SO_TX_BYTES, 23u},
    {"constant.IPX_PTYPE", IPX_PTYPE, 16384u},
    {"constant.IPX_FILTERPTYPE", IPX_FILTERPTYPE, 16385u},
    {"constant.IPX_DSTYPE", IPX_DSTYPE, 16386u},
    {"constant.IPX_STOPFILTERPTYPE", IPX_STOPFILTERPTYPE, 16387u},
    {"constant.IPX_MAXSIZE", IPX_MAXSIZE, 16390u},
    {"constant.IPX_ADDRESS", IPX_ADDRESS, 16391u},
    {"constant.IPX_GETNETINFO", IPX_GETNETINFO, 16392u},
    {"constant.IPX_GETNETINFO_NORIP", IPX_GETNETINFO_NORIP, 16393u},
    {"constant.IPX_MAX_ADAPTER_NUM", IPX_MAX_ADAPTER_NUM, 16397u},
    {"constant.IPX_RECEIVE_BROADCAST", IPX_RECEIVE_BROADCAST, 16399u},
    {"constant.IPX_IMMEDIATESPXACK", IPX_IMMEDIATESPXACK, 16400u},
    {"sizeof.ciuki_sockaddr_ipx", sizeof(struct ciuki_sockaddr_ipx), 16u},
    {"alignof.ciuki_sockaddr_ipx", _Alignof(struct ciuki_sockaddr_ipx), 2u},
    {"offsetof.ciuki_sockaddr_ipx.family", __builtin_offsetof(struct ciuki_sockaddr_ipx, family), 0u},
    {"offsetof.ciuki_sockaddr_ipx.network", __builtin_offsetof(struct ciuki_sockaddr_ipx, network), 2u},
    {"offsetof.ciuki_sockaddr_ipx.node", __builtin_offsetof(struct ciuki_sockaddr_ipx, node), 6u},
    {"offsetof.ciuki_sockaddr_ipx.socket", __builtin_offsetof(struct ciuki_sockaddr_ipx, socket), 12u},
    {"offsetof.ciuki_sockaddr_ipx.reserved", __builtin_offsetof(struct ciuki_sockaddr_ipx, reserved), 14u},
    {"sizeof.ciuki_ipx_address_data", sizeof(struct ciuki_ipx_address_data), 24u},
    {"alignof.ciuki_ipx_address_data", _Alignof(struct ciuki_ipx_address_data), 4u},
    {"offsetof.ciuki_ipx_address_data.adapternum", __builtin_offsetof(struct ciuki_ipx_address_data, adapternum), 0u},
    {"offsetof.ciuki_ipx_address_data.netnum", __builtin_offsetof(struct ciuki_ipx_address_data, netnum), 4u},
    {"offsetof.ciuki_ipx_address_data.nodenum", __builtin_offsetof(struct ciuki_ipx_address_data, nodenum), 8u},
    {"offsetof.ciuki_ipx_address_data.wan", __builtin_offsetof(struct ciuki_ipx_address_data, wan), 14u},
    {"offsetof.ciuki_ipx_address_data.status", __builtin_offsetof(struct ciuki_ipx_address_data, status), 15u},
    {"offsetof.ciuki_ipx_address_data.maxpkt", __builtin_offsetof(struct ciuki_ipx_address_data, maxpkt), 16u},
    {"offsetof.ciuki_ipx_address_data.linkspeed", __builtin_offsetof(struct ciuki_ipx_address_data, linkspeed), 20u},
    {"sizeof.ciuki_ipx_netnum_data", sizeof(struct ciuki_ipx_netnum_data), 20u},
    {"alignof.ciuki_ipx_netnum_data", _Alignof(struct ciuki_ipx_netnum_data), 4u},
    {"offsetof.ciuki_ipx_netnum_data.netnum", __builtin_offsetof(struct ciuki_ipx_netnum_data, netnum), 0u},
    {"offsetof.ciuki_ipx_netnum_data.hopcount", __builtin_offsetof(struct ciuki_ipx_netnum_data, hopcount), 4u},
    {"offsetof.ciuki_ipx_netnum_data.netdelay", __builtin_offsetof(struct ciuki_ipx_netnum_data, netdelay), 6u},
    {"offsetof.ciuki_ipx_netnum_data.cardnum", __builtin_offsetof(struct ciuki_ipx_netnum_data, cardnum), 8u},
    {"offsetof.ciuki_ipx_netnum_data.router", __builtin_offsetof(struct ciuki_ipx_netnum_data, router), 12u},
    {"offsetof.ciuki_ipx_netnum_data.reserved", __builtin_offsetof(struct ciuki_ipx_netnum_data, reserved), 18u},
    {"sizeof.ciuki_socket_linger", sizeof(struct ciuki_socket_linger), 8u},
    {"alignof.ciuki_socket_linger", _Alignof(struct ciuki_socket_linger), 4u},
    {"offsetof.ciuki_socket_linger.on", __builtin_offsetof(struct ciuki_socket_linger, on), 0u},
    {"offsetof.ciuki_socket_linger.seconds", __builtin_offsetof(struct ciuki_socket_linger, seconds), 4u},
    {"constant.SOCK_STREAM", SOCK_STREAM, 1u},
    {"constant.SOCK_DGRAM", SOCK_DGRAM, 2u},
    {"constant.SOCK_RAW", SOCK_RAW, 3u},
    {"constant.CIUKI_SYS_NET_INFO", CIUKI_SYS_NET_INFO, 100u},
    {"constant.CIUKI_SYS_SECURITY", CIUKI_SYS_SECURITY, 101u},
    {"constant.CIUKI_SECURITY_VERSION", CIUKI_SECURITY_VERSION, 1u},
    {"constant.CIUKI_UID_SYSTEM", CIUKI_UID_SYSTEM, 0u},
    {"constant.CIUKI_UID_ADMINISTRATOR", CIUKI_UID_ADMINISTRATOR, 500u},
    {"constant.CIUKI_UID_GUEST", CIUKI_UID_GUEST, 501u},
    {"constant.CIUKI_UID_FIRST_USER", CIUKI_UID_FIRST_USER, 1000u},
    {"constant.CIUKI_UID_LAST_USER", CIUKI_UID_LAST_USER, 0xfffffffeu},
    {"constant.CIUKI_UID_INVALID", CIUKI_UID_INVALID, 0xffffffffu},
    {"constant.CIUKI_GID_SYSTEM", CIUKI_GID_SYSTEM, 0u},
    {"constant.CIUKI_GID_ADMINISTRATORS", CIUKI_GID_ADMINISTRATORS, 544u},
    {"constant.CIUKI_GID_USERS", CIUKI_GID_USERS, 545u},
    {"constant.CIUKI_GID_GUESTS", CIUKI_GID_GUESTS, 546u},
    {"constant.CIUKI_GID_INVALID", CIUKI_GID_INVALID, 0xffffffffu},
    {"constant.CIUKI_SECURITY_GROUP_MAX", CIUKI_SECURITY_GROUP_MAX, 8u},
    {"constant.CIUKI_SECURITY_PROFILE_PATH_MAX", CIUKI_SECURITY_PROFILE_PATH_MAX, 64u},
    {"constant.CIUKI_SECURITY_SESSION_MAX", CIUKI_SECURITY_SESSION_MAX, 4u},
    {"constant.CIUKI_CRED_INTERACTIVE", CIUKI_CRED_INTERACTIVE, 0x00000001u},
    {"constant.CIUKI_CRED_SAFE_RECOVERY", CIUKI_CRED_SAFE_RECOVERY, 0x00000002u},
    {"constant.CIUKI_SECURITY_QUERY_SELF", CIUKI_SECURITY_QUERY_SELF, 1u},
    {"constant.CIUKI_SECURITY_QUERY_PROCESS", CIUKI_SECURITY_QUERY_PROCESS, 2u},
    {"constant.CIUKI_SECURITY_QUERY_PEER", CIUKI_SECURITY_QUERY_PEER, 3u},
    {"constant.CIUKI_SECURITY_SESSION_CREATE", CIUKI_SECURITY_SESSION_CREATE, 4u},
    {"constant.CIUKI_SECURITY_SPAWN_CREDENTIAL", CIUKI_SECURITY_SPAWN_CREDENTIAL, 5u},
    {"constant.CIUKI_SECURITY_SESSION_END", CIUKI_SECURITY_SESSION_END, 6u},
    {"constant.CIUKI_SECURITY_SESSION_QUERY", CIUKI_SECURITY_SESSION_QUERY, 7u},
    {"constant.CIUKI_SECURITY_END_BEGIN", CIUKI_SECURITY_END_BEGIN, 0x00000001u},
    {"constant.CIUKI_SECURITY_END_COLLECT", CIUKI_SECURITY_END_COLLECT, 0x00000002u},
    {"constant.CIUKI_SECURITY_SESSION_ACTIVE", CIUKI_SECURITY_SESSION_ACTIVE, 1u},
    {"constant.CIUKI_SECURITY_SESSION_CLOSING", CIUKI_SECURITY_SESSION_CLOSING, 2u},
    {"constant.CIUKI_SECURITY_SESSION_DEAD", CIUKI_SECURITY_SESSION_DEAD, 3u},
    {"constant.CIUKI_SECURITY_SESSION_LAUNCH", CIUKI_SECURITY_SESSION_LAUNCH, 8u},
    {"constant.CIUKI_SECURITY_LAUNCH_POLL", CIUKI_SECURITY_LAUNCH_POLL, 9u},
    {"constant.CIUKI_SECURITY_SECURE_ENTER", CIUKI_SECURITY_SECURE_ENTER, 10u},
    {"constant.CIUKI_SECURITY_SECURE_LEAVE", CIUKI_SECURITY_SECURE_LEAVE, 11u},
    {"constant.CIUKI_SECURITY_SERVICE_CONNECT", CIUKI_SECURITY_SERVICE_CONNECT, 12u},
    {"constant.CIUKI_SECURITY_SERVICE_ACCEPT", CIUKI_SECURITY_SERVICE_ACCEPT, 13u},
    {"constant.CIUKI_SECURITY_SERVICE_CANCEL", CIUKI_SECURITY_SERVICE_CANCEL, 14u},
    {"constant.CIUKI_SECURITY_SERVICE_LISTEN", CIUKI_SECURITY_SERVICE_LISTEN, 15u},
    {"constant.CIUKI_SECURITY_SPAWN_REMOTE", CIUKI_SECURITY_SPAWN_REMOTE, 16u},
    {"constant.CIUKI_SECURITY_REGISTRY_CACHE_QUERY", CIUKI_SECURITY_REGISTRY_CACHE_QUERY, 17u},
    {"constant.CIUKI_SECURITY_REGISTRY_CACHE_PUBLISH", CIUKI_SECURITY_REGISTRY_CACHE_PUBLISH, 18u},
    /* fx-sshcmd: the REMOTE logon session (ssh-admin.md 5.7). */
    {"constant.CIUKI_SECURITY_REMOTE_SESSION_CREATE", CIUKI_SECURITY_REMOTE_SESSION_CREATE, 19u},
    {"constant.CIUKI_SECURITY_REMOTE_SESSION_END", CIUKI_SECURITY_REMOTE_SESSION_END, 20u},
    {"constant.CIUKI_SECURITY_REMOTE_SESSION_QUERY", CIUKI_SECURITY_REMOTE_SESSION_QUERY, 21u},
    {"constant.CIUKI_SECURITY_SESSION_KIND_CONSOLE", CIUKI_SECURITY_SESSION_KIND_CONSOLE, 1u},
    {"constant.CIUKI_SECURITY_SESSION_KIND_REMOTE", CIUKI_SECURITY_SESSION_KIND_REMOTE, 2u},
    {"constant.CIUKI_SECURITY_REMOTE_PEER_MAX", CIUKI_SECURITY_REMOTE_PEER_MAX, 48u},
    {"constant.CIUKI_SECURITY_REMOTE_END_GRACE_MS", CIUKI_SECURITY_REMOTE_END_GRACE_MS, 5000u},
    {"constant.CIUKI_SECURITY_REMOTE_SESSION_MAX", CIUKI_SECURITY_REMOTE_SESSION_MAX, 4u},
    /* fx-xf5 round 3: an open file handed over a service link (call 101 operation 22). */
    {"constant.CIUKI_SECURITY_SERVICE_FILE", CIUKI_SECURITY_SERVICE_FILE, 22u},
    {"constant.CIUKI_SECURITY_FILE_VERSION", CIUKI_SECURITY_FILE_VERSION, 1u},
    {"constant.CIUKI_SECURITY_FILE_GIVE", CIUKI_SECURITY_FILE_GIVE, 1u},
    {"constant.CIUKI_SECURITY_FILE_TAKE", CIUKI_SECURITY_FILE_TAKE, 2u},
    {"constant.CIUKI_SECURITY_FILE_WIN32", CIUKI_SECURITY_FILE_WIN32, 1u},
    {"constant.CIUKI_SECURITY_FILE_NONE", CIUKI_SECURITY_FILE_NONE, 0xffffffffu},
    {"constant.CIUKI_SECURITY_FILE_SLOTS", CIUKI_SECURITY_FILE_SLOTS, 2u},
    /* fx-instacc round 4: the resolved access decision for a path as an account (call 101 operation 23). */
    {"constant.CIUKI_SECURITY_PATH_CHECK", CIUKI_SECURITY_PATH_CHECK, 23u},
    {"constant.CIUKI_SECURITY_PATH_CHECK_VERSION", CIUKI_SECURITY_PATH_CHECK_VERSION, 2u},
    {"constant.CIUKI_SECURITY_PATH_CHECK_MISSING", CIUKI_SECURITY_PATH_CHECK_MISSING, 1u},
    {"constant.CIUKI_PATH_ACCESS_READ", CIUKI_PATH_ACCESS_READ, 1u},
    {"constant.CIUKI_PATH_ACCESS_EXEC", CIUKI_PATH_ACCESS_EXEC, 2u},
    {"constant.CIUKI_PATH_ACCESS_TRAVERSE", CIUKI_PATH_ACCESS_TRAVERSE, 4u},
    {"constant.CIUKI_PATH_ACCESS_WRITE", CIUKI_PATH_ACCESS_WRITE, 8u},
    {"constant.CIUKI_PATH_ACCESS_ADD", CIUKI_PATH_ACCESS_ADD, 16u},
    {"constant.CIUKI_PATH_ACCESS_REMOVE", CIUKI_PATH_ACCESS_REMOVE, 32u},
    {"constant.CIUKI_PATH_ACCESS_RENAME", CIUKI_PATH_ACCESS_RENAME, 64u},
    {"constant.CIUKI_PATH_ACCESS_META", CIUKI_PATH_ACCESS_META, 128u},
    {"constant.CIUKI_PATH_KIND_ABSENT", CIUKI_PATH_KIND_ABSENT, 0u},
    {"constant.CIUKI_PATH_KIND_FILE", CIUKI_PATH_KIND_FILE, 1u},
    {"constant.CIUKI_PATH_KIND_DIRECTORY", CIUKI_PATH_KIND_DIRECTORY, 2u},
    /* fx-instacc round 5 (D2): restart pins, record version 2 (call 101 operations 23 and 24). */
    {"constant.CIUKI_SECURITY_PATH_CHECK_PIN", CIUKI_SECURITY_PATH_CHECK_PIN, 2u},
    {"constant.CIUKI_SECURITY_PATH_CHECK_PIN_PARENT", CIUKI_SECURITY_PATH_CHECK_PIN_PARENT, 4u},
    {"constant.CIUKI_PATH_STATE_OBJECT_PINNED", CIUKI_PATH_STATE_OBJECT_PINNED, 1u},
    {"constant.CIUKI_PATH_STATE_PARENT_PINNED", CIUKI_PATH_STATE_PARENT_PINNED, 2u},
    {"constant.CIUKI_PATH_STATE_OBJECT_TOUCHED", CIUKI_PATH_STATE_OBJECT_TOUCHED, 4u},
    {"constant.CIUKI_PATH_STATE_PARENT_TOUCHED", CIUKI_PATH_STATE_PARENT_TOUCHED, 8u},
    {"constant.CIUKI_PATH_PINS_MAX", CIUKI_PATH_PINS_MAX, 256u},
    {"constant.CIUKI_SECURITY_PATH_PINS", CIUKI_SECURITY_PATH_PINS, 24u},
    {"constant.CIUKI_SECURITY_PATH_PINS_VERSION", CIUKI_SECURITY_PATH_PINS_VERSION, 1u},
    {"constant.CIUKI_SECURITY_PATH_PINS_BEGIN", CIUKI_SECURITY_PATH_PINS_BEGIN, 1u},
    {"constant.CIUKI_SECURITY_PATH_PINS_COMMIT", CIUKI_SECURITY_PATH_PINS_COMMIT, 2u},
    {"constant.CIUKI_SECURITY_PRINT_CONSENT", CIUKI_SECURITY_PRINT_CONSENT, 25u},
    {"constant.CIUKI_SECURITY_PRINT_CONSENT_VERSION", CIUKI_SECURITY_PRINT_CONSENT_VERSION, 1u},
    {"constant.CIUKI_PRINT_CONSENT_GRANT", CIUKI_PRINT_CONSENT_GRANT, 1u},
    {"constant.CIUKI_PRINT_CONSENT_REVOKE", CIUKI_PRINT_CONSENT_REVOKE, 2u},
    {"constant.CIUKI_PRINT_CONSENT_CHECK", CIUKI_PRINT_CONSENT_CHECK, 3u},
    {"constant.CIUKI_PRINT_CONSENT_CONSUME", CIUKI_PRINT_CONSENT_CONSUME, 1u},
    {"constant.CIUKI_PRINT_CONSENT_TTL_MS", CIUKI_PRINT_CONSENT_TTL_MS, 600000u},
    {"constant.CIUKI_PRINT_CONSENT_MAX", CIUKI_PRINT_CONSENT_MAX, 16u},
    {"constant.CIUKI_PRINT_TARGET_MAX", CIUKI_PRINT_TARGET_MAX, 128u},
    {"constant.CIUKI_SECURITY_LAUNCH_DESKTOP", CIUKI_SECURITY_LAUNCH_DESKTOP, 1u},
    {"constant.CIUKI_SECURITY_LAUNCH_W32SRV", CIUKI_SECURITY_LAUNCH_W32SRV, 2u},
    {"constant.CIUKI_SECURITY_LAUNCH_PREPARING", CIUKI_SECURITY_LAUNCH_PREPARING, 1u},
    {"constant.CIUKI_SECURITY_LAUNCH_READY", CIUKI_SECURITY_LAUNCH_READY, 2u},
    {"constant.CIUKI_SECURITY_LAUNCH_RUNNING", CIUKI_SECURITY_LAUNCH_RUNNING, 3u},
    {"constant.CIUKI_SECURITY_LAUNCH_FAILED", CIUKI_SECURITY_LAUNCH_FAILED, 4u},
    {"constant.CIUKI_SECURITY_SECURE_LOCK", CIUKI_SECURITY_SECURE_LOCK, 1u},
    {"constant.CIUKI_SECURITY_SECURE_SAVER", CIUKI_SECURITY_SECURE_SAVER, 2u},
    {"constant.CIUKI_SECURITY_SECURE_RESUME", CIUKI_SECURITY_SECURE_RESUME, 3u},
    {"constant.CIUKI_SECURITY_SECURE_ATTENTION", CIUKI_SECURITY_SECURE_ATTENTION, 4u},
    {"constant.CIUKI_SECURITY_CONSOLE_TRUSTED", CIUKI_SECURITY_CONSOLE_TRUSTED, 1u},
    {"constant.CIUKI_SECURITY_CONSOLE_USER", CIUKI_SECURITY_CONSOLE_USER, 2u},
    {"constant.CIUKI_SECURITY_ROLE_NONE", CIUKI_SECURITY_ROLE_NONE, 0u},
    {"constant.CIUKI_SECURITY_ROLE_LOGON", CIUKI_SECURITY_ROLE_LOGON, 1u},
    {"constant.CIUKI_SECURITY_ROLE_LOGON_UI", CIUKI_SECURITY_ROLE_LOGON_UI, 2u},
    {"constant.CIUKI_SECURITY_ROLE_ACCOUNT", CIUKI_SECURITY_ROLE_ACCOUNT, 3u},
    {"constant.CIUKI_SECURITY_ROLE_OWNER", CIUKI_SECURITY_ROLE_OWNER, 4u},
    {"constant.CIUKI_SECURITY_ROLE_REGISTRY", CIUKI_SECURITY_ROLE_REGISTRY, 5u},
    {"constant.CIUKI_SECURITY_ROLE_DESKTOP", CIUKI_SECURITY_ROLE_DESKTOP, 6u},
    {"constant.CIUKI_SECURITY_ROLE_W32SRV", CIUKI_SECURITY_ROLE_W32SRV, 7u},
    {"constant.CIUKI_SECURITY_ROLE_SETUP", CIUKI_SECURITY_ROLE_SETUP, 8u},
    {"constant.CIUKI_SECURITY_ROLE_SSHD", CIUKI_SECURITY_ROLE_SSHD, 9u},
    {"constant.CIUKI_SECURITY_ROLE_PRINT", CIUKI_SECURITY_ROLE_PRINT, 10u},
    {"constant.CIUKI_SECURITY_SERVICE_AUTH", CIUKI_SECURITY_SERVICE_AUTH, 1u},
    {"constant.CIUKI_SECURITY_SERVICE_ACCOUNTS", CIUKI_SECURITY_SERVICE_ACCOUNTS, 2u},
    {"constant.CIUKI_SECURITY_SERVICE_OWNER", CIUKI_SECURITY_SERVICE_OWNER, 3u},
    {"constant.CIUKI_SECURITY_SERVICE_REGISTRY", CIUKI_SECURITY_SERVICE_REGISTRY, 4u},
    {"constant.CIUKI_SECURITY_SERVICE_LOGON", CIUKI_SECURITY_SERVICE_LOGON, 5u},
    {"constant.CIUKI_SECURITY_SERVICE_W32SRV", CIUKI_SECURITY_SERVICE_W32SRV, 6u},
    {"constant.CIUKI_SECURITY_SERVICE_DESKTOP", CIUKI_SECURITY_SERVICE_DESKTOP, 7u},
    {"constant.CIUKI_SECURITY_SERVICE_PRINT", CIUKI_SECURITY_SERVICE_PRINT, 8u},
    {"constant.CIUKI_SECURITY_SERVICE_BODY_MAX", CIUKI_SECURITY_SERVICE_BODY_MAX, 8192u},
    {"constant.CIUKI_SECURITY_SERVICE_PENDING_MAX", CIUKI_SECURITY_SERVICE_PENDING_MAX, 8u},
    {"constant.CIUKI_SECURITY_SERVICE_FRAGMENT_MAX", CIUKI_SECURITY_SERVICE_FRAGMENT_MAX, 192u},
    {"constant.CIUKI_SECURITY_LAUNCH_TIMEOUT_MS", CIUKI_SECURITY_LAUNCH_TIMEOUT_MS, 30000u},
    {"constant.CIUKI_SECURITY_SERVICE_TIMEOUT_MS", CIUKI_SECURITY_SERVICE_TIMEOUT_MS, 5000u},
    {"sizeof.ciuki_security_launch", sizeof(struct ciuki_security_launch), 96u},
    {"alignof.ciuki_security_launch", _Alignof(struct ciuki_security_launch), 4u},
    {"offsetof.ciuki_security_launch.version", __builtin_offsetof(struct ciuki_security_launch, version), 0u},
    {"offsetof.ciuki_security_launch.size", __builtin_offsetof(struct ciuki_security_launch, size), 4u},
    {"offsetof.ciuki_security_launch.purpose", __builtin_offsetof(struct ciuki_security_launch, purpose), 8u},
    {"offsetof.ciuki_security_launch.flags", __builtin_offsetof(struct ciuki_security_launch, flags), 12u},
    {"offsetof.ciuki_security_launch.session_id", __builtin_offsetof(struct ciuki_security_launch, session_id), 16u},
    {"offsetof.ciuki_security_launch.session_generation", __builtin_offsetof(struct ciuki_security_launch, session_generation), 20u},
    {"offsetof.ciuki_security_launch.launch_id", __builtin_offsetof(struct ciuki_security_launch, launch_id), 24u},
    {"offsetof.ciuki_security_launch.launch_generation", __builtin_offsetof(struct ciuki_security_launch, launch_generation), 28u},
    {"offsetof.ciuki_security_launch.pid", __builtin_offsetof(struct ciuki_security_launch, pid), 32u},
    {"offsetof.ciuki_security_launch.process_generation", __builtin_offsetof(struct ciuki_security_launch, process_generation), 36u},
    {"offsetof.ciuki_security_launch.control_fd", __builtin_offsetof(struct ciuki_security_launch, control_fd), 40u},
    {"offsetof.ciuki_security_launch.child_ready_fd", __builtin_offsetof(struct ciuki_security_launch, child_ready_fd), 44u},
    {"offsetof.ciuki_security_launch.child_console_fd", __builtin_offsetof(struct ciuki_security_launch, child_console_fd), 48u},
    {"offsetof.ciuki_security_launch.child_display_fd", __builtin_offsetof(struct ciuki_security_launch, child_display_fd), 52u},
    {"offsetof.ciuki_security_launch.child_input_fd", __builtin_offsetof(struct ciuki_security_launch, child_input_fd), 56u},
    {"offsetof.ciuki_security_launch.child_service_fd", __builtin_offsetof(struct ciuki_security_launch, child_service_fd), 60u},
    {"offsetof.ciuki_security_launch.service_generation", __builtin_offsetof(struct ciuki_security_launch, service_generation), 64u},
    {"offsetof.ciuki_security_launch.grant_generation", __builtin_offsetof(struct ciuki_security_launch, grant_generation), 68u},
    {"offsetof.ciuki_security_launch.state", __builtin_offsetof(struct ciuki_security_launch, state), 72u},
    {"offsetof.ciuki_security_launch.error", __builtin_offsetof(struct ciuki_security_launch, error), 76u},
    {"offsetof.ciuki_security_launch.activation_console_epoch", __builtin_offsetof(struct ciuki_security_launch, activation_console_epoch), 80u},
    {"offsetof.ciuki_security_launch.activation_authentication_epoch", __builtin_offsetof(struct ciuki_security_launch, activation_authentication_epoch), 84u},
    {"offsetof.ciuki_security_launch.reserved", __builtin_offsetof(struct ciuki_security_launch, reserved), 88u},
    {"sizeof.ciuki_security_console", sizeof(struct ciuki_security_console), 64u},
    {"alignof.ciuki_security_console", _Alignof(struct ciuki_security_console), 4u},
    {"offsetof.ciuki_security_console.version", __builtin_offsetof(struct ciuki_security_console, version), 0u},
    {"offsetof.ciuki_security_console.size", __builtin_offsetof(struct ciuki_security_console, size), 4u},
    {"offsetof.ciuki_security_console.session_id", __builtin_offsetof(struct ciuki_security_console, session_id), 8u},
    {"offsetof.ciuki_security_console.session_generation", __builtin_offsetof(struct ciuki_security_console, session_generation), 12u},
    {"offsetof.ciuki_security_console.console_generation", __builtin_offsetof(struct ciuki_security_console, console_generation), 16u},
    {"offsetof.ciuki_security_console.reason", __builtin_offsetof(struct ciuki_security_console, reason), 20u},
    {"offsetof.ciuki_security_console.grant_generation", __builtin_offsetof(struct ciuki_security_console, grant_generation), 24u},
    {"offsetof.ciuki_security_console.restore_cookie_lo", __builtin_offsetof(struct ciuki_security_console, restore_cookie_lo), 28u},
    {"offsetof.ciuki_security_console.restore_cookie_hi", __builtin_offsetof(struct ciuki_security_console, restore_cookie_hi), 32u},
    {"offsetof.ciuki_security_console.state", __builtin_offsetof(struct ciuki_security_console, state), 36u},
    {"offsetof.ciuki_security_console.authentication_required", __builtin_offsetof(struct ciuki_security_console, authentication_required), 40u},
    {"offsetof.ciuki_security_console.console_epoch", __builtin_offsetof(struct ciuki_security_console, console_epoch), 44u},
    {"offsetof.ciuki_security_console.authentication_epoch", __builtin_offsetof(struct ciuki_security_console, authentication_epoch), 48u},
    {"offsetof.ciuki_security_console.reserved", __builtin_offsetof(struct ciuki_security_console, reserved), 52u},
    {"sizeof.ciuki_security_remote", sizeof(struct ciuki_security_remote), 128u},
    {"alignof.ciuki_security_remote", _Alignof(struct ciuki_security_remote), 4u},
    {"offsetof.ciuki_security_remote.version", __builtin_offsetof(struct ciuki_security_remote, version), 0u},
    {"offsetof.ciuki_security_remote.size", __builtin_offsetof(struct ciuki_security_remote, size), 4u},
    {"offsetof.ciuki_security_remote.session_id", __builtin_offsetof(struct ciuki_security_remote, session_id), 8u},
    {"offsetof.ciuki_security_remote.kind", __builtin_offsetof(struct ciuki_security_remote, kind), 12u},
    {"offsetof.ciuki_security_remote.uid", __builtin_offsetof(struct ciuki_security_remote, uid), 16u},
    {"offsetof.ciuki_security_remote.state", __builtin_offsetof(struct ciuki_security_remote, state), 20u},
    {"offsetof.ciuki_security_remote.creator_pid", __builtin_offsetof(struct ciuki_security_remote, creator_pid), 24u},
    {"offsetof.ciuki_security_remote.members", __builtin_offsetof(struct ciuki_security_remote, members), 28u},
    {"offsetof.ciuki_security_remote.console_session_id", __builtin_offsetof(struct ciuki_security_remote, console_session_id), 32u},
    {"offsetof.ciuki_security_remote.console_uid", __builtin_offsetof(struct ciuki_security_remote, console_uid), 36u},
    {"offsetof.ciuki_security_remote.started_ms_lo", __builtin_offsetof(struct ciuki_security_remote, started_ms_lo), 40u},
    {"offsetof.ciuki_security_remote.started_ms_hi", __builtin_offsetof(struct ciuki_security_remote, started_ms_hi), 44u},
    {"offsetof.ciuki_security_remote.peer", __builtin_offsetof(struct ciuki_security_remote, peer), 48u},
    {"offsetof.ciuki_security_remote.console_state", __builtin_offsetof(struct ciuki_security_remote, console_state), 96u},
    {"offsetof.ciuki_security_remote.reserved", __builtin_offsetof(struct ciuki_security_remote, reserved), 100u},
    {"sizeof.ciuki_security_link", sizeof(struct ciuki_security_link), 64u},
    {"alignof.ciuki_security_link", _Alignof(struct ciuki_security_link), 4u},
    {"offsetof.ciuki_security_link.version", __builtin_offsetof(struct ciuki_security_link, version), 0u},
    {"offsetof.ciuki_security_link.size", __builtin_offsetof(struct ciuki_security_link, size), 4u},
    {"offsetof.ciuki_security_link.service", __builtin_offsetof(struct ciuki_security_link, service), 8u},
    {"offsetof.ciuki_security_link.flags", __builtin_offsetof(struct ciuki_security_link, flags), 12u},
    {"offsetof.ciuki_security_link.endpoint_fd", __builtin_offsetof(struct ciuki_security_link, endpoint_fd), 16u},
    {"offsetof.ciuki_security_link.endpoint_generation", __builtin_offsetof(struct ciuki_security_link, endpoint_generation), 20u},
    {"offsetof.ciuki_security_link.server_role", __builtin_offsetof(struct ciuki_security_link, server_role), 24u},
    {"offsetof.ciuki_security_link.peer_pid", __builtin_offsetof(struct ciuki_security_link, peer_pid), 28u},
    {"offsetof.ciuki_security_link.peer_process_generation", __builtin_offsetof(struct ciuki_security_link, peer_process_generation), 32u},
    {"offsetof.ciuki_security_link.peer_role", __builtin_offsetof(struct ciuki_security_link, peer_role), 36u},
    {"offsetof.ciuki_security_link.session_id", __builtin_offsetof(struct ciuki_security_link, session_id), 40u},
    {"offsetof.ciuki_security_link.service_generation", __builtin_offsetof(struct ciuki_security_link, service_generation), 44u},
    {"offsetof.ciuki_security_link.request_id_lo", __builtin_offsetof(struct ciuki_security_link, request_id_lo), 48u},
    {"offsetof.ciuki_security_link.request_id_hi", __builtin_offsetof(struct ciuki_security_link, request_id_hi), 52u},
    {"offsetof.ciuki_security_link.reserved", __builtin_offsetof(struct ciuki_security_link, reserved), 56u},
    {"sizeof.ciuki_security_file", sizeof(struct ciuki_security_file), 32u},
    {"alignof.ciuki_security_file", _Alignof(struct ciuki_security_file), 4u},
    {"offsetof.ciuki_security_file.version", __builtin_offsetof(struct ciuki_security_file, version), 0u},
    {"offsetof.ciuki_security_file.size", __builtin_offsetof(struct ciuki_security_file, size), 4u},
    {"offsetof.ciuki_security_file.action", __builtin_offsetof(struct ciuki_security_file, action), 8u},
    {"offsetof.ciuki_security_file.flags", __builtin_offsetof(struct ciuki_security_file, flags), 12u},
    {"offsetof.ciuki_security_file.endpoint_fd", __builtin_offsetof(struct ciuki_security_file, endpoint_fd), 16u},
    {"offsetof.ciuki_security_file.slot", __builtin_offsetof(struct ciuki_security_file, slot), 20u},
    {"offsetof.ciuki_security_file.file", __builtin_offsetof(struct ciuki_security_file, file), 24u},
    {"offsetof.ciuki_security_file.access", __builtin_offsetof(struct ciuki_security_file, access), 28u},
    {"sizeof.ciuki_security_path_check", sizeof(struct ciuki_security_path_check), 672u},
    {"alignof.ciuki_security_path_check", _Alignof(struct ciuki_security_path_check), 4u},
    {"offsetof.ciuki_security_path_check.version", __builtin_offsetof(struct ciuki_security_path_check, version), 0u},
    {"offsetof.ciuki_security_path_check.size", __builtin_offsetof(struct ciuki_security_path_check, size), 4u},
    {"offsetof.ciuki_security_path_check.access", __builtin_offsetof(struct ciuki_security_path_check, access), 8u},
    {"offsetof.ciuki_security_path_check.parent_access", __builtin_offsetof(struct ciuki_security_path_check, parent_access), 12u},
    {"offsetof.ciuki_security_path_check.uid", __builtin_offsetof(struct ciuki_security_path_check, uid), 16u},
    {"offsetof.ciuki_security_path_check.group_count", __builtin_offsetof(struct ciuki_security_path_check, group_count), 20u},
    {"offsetof.ciuki_security_path_check.groups", __builtin_offsetof(struct ciuki_security_path_check, groups), 24u},
    {"offsetof.ciuki_security_path_check.flags", __builtin_offsetof(struct ciuki_security_path_check, flags), 56u},
    {"offsetof.ciuki_security_path_check.kind", __builtin_offsetof(struct ciuki_security_path_check, kind), 60u},
    {"offsetof.ciuki_security_path_check.result", __builtin_offsetof(struct ciuki_security_path_check, result), 64u},
    {"offsetof.ciuki_security_path_check.profile_uid", __builtin_offsetof(struct ciuki_security_path_check, profile_uid), 68u},
    {"offsetof.ciuki_security_path_check.object", __builtin_offsetof(struct ciuki_security_path_check, object), 72u},
    {"offsetof.ciuki_security_path_check.parent", __builtin_offsetof(struct ciuki_security_path_check, parent), 104u},
    {"offsetof.ciuki_security_path_check.path", __builtin_offsetof(struct ciuki_security_path_check, path), 136u},
    {"offsetof.ciuki_security_path_check.state", __builtin_offsetof(struct ciuki_security_path_check, state), 396u},
    {"offsetof.ciuki_security_path_check.reserved", __builtin_offsetof(struct ciuki_security_path_check, reserved), 400u},
    {"offsetof.ciuki_security_path_check.physical", __builtin_offsetof(struct ciuki_security_path_check, physical), 404u},
    {"sizeof.ciuki_security_path_pins", sizeof(struct ciuki_security_path_pins), 16u},
    {"alignof.ciuki_security_path_pins", _Alignof(struct ciuki_security_path_pins), 4u},
    {"offsetof.ciuki_security_path_pins.version", __builtin_offsetof(struct ciuki_security_path_pins, version), 0u},
    {"offsetof.ciuki_security_path_pins.size", __builtin_offsetof(struct ciuki_security_path_pins, size), 4u},
    {"offsetof.ciuki_security_path_pins.action", __builtin_offsetof(struct ciuki_security_path_pins, action), 8u},
    {"offsetof.ciuki_security_path_pins.count", __builtin_offsetof(struct ciuki_security_path_pins, count), 12u},
    {"sizeof.ciuki_security_print_consent", sizeof(struct ciuki_security_print_consent), 256u},
    {"alignof.ciuki_security_print_consent", _Alignof(struct ciuki_security_print_consent), 4u},
    {"offsetof.ciuki_security_print_consent.version", __builtin_offsetof(struct ciuki_security_print_consent, version), 0u},
    {"offsetof.ciuki_security_print_consent.size", __builtin_offsetof(struct ciuki_security_print_consent, size), 4u},
    {"offsetof.ciuki_security_print_consent.action", __builtin_offsetof(struct ciuki_security_print_consent, action), 8u},
    {"offsetof.ciuki_security_print_consent.flags", __builtin_offsetof(struct ciuki_security_print_consent, flags), 12u},
    {"offsetof.ciuki_security_print_consent.ticket_lo", __builtin_offsetof(struct ciuki_security_print_consent, ticket_lo), 16u},
    {"offsetof.ciuki_security_print_consent.ticket_hi", __builtin_offsetof(struct ciuki_security_print_consent, ticket_hi), 20u},
    {"offsetof.ciuki_security_print_consent.endpoint_fd", __builtin_offsetof(struct ciuki_security_print_consent, endpoint_fd), 24u},
    {"offsetof.ciuki_security_print_consent.profile_bytes", __builtin_offsetof(struct ciuki_security_print_consent, profile_bytes), 28u},
    {"offsetof.ciuki_security_print_consent.manifest", __builtin_offsetof(struct ciuki_security_print_consent, manifest), 32u},
    {"offsetof.ciuki_security_print_consent.target", __builtin_offsetof(struct ciuki_security_print_consent, target), 64u},
    {"offsetof.ciuki_security_print_consent.profile", __builtin_offsetof(struct ciuki_security_print_consent, profile), 192u},
    {"sizeof.ciuki_credential", sizeof(struct ciuki_credential), 64u},
    {"alignof.ciuki_credential", _Alignof(struct ciuki_credential), 4u},
    {"offsetof.ciuki_credential.version", __builtin_offsetof(struct ciuki_credential, version), 0u},
    {"offsetof.ciuki_credential.size", __builtin_offsetof(struct ciuki_credential, size), 4u},
    {"offsetof.ciuki_credential.uid", __builtin_offsetof(struct ciuki_credential, uid), 8u},
    {"offsetof.ciuki_credential.primary_gid", __builtin_offsetof(struct ciuki_credential, primary_gid), 12u},
    {"offsetof.ciuki_credential.group_count", __builtin_offsetof(struct ciuki_credential, group_count), 16u},
    {"offsetof.ciuki_credential.groups", __builtin_offsetof(struct ciuki_credential, groups), 20u},
    {"offsetof.ciuki_credential.session_id", __builtin_offsetof(struct ciuki_credential, session_id), 52u},
    {"offsetof.ciuki_credential.flags", __builtin_offsetof(struct ciuki_credential, flags), 56u},
    {"offsetof.ciuki_credential.reserved", __builtin_offsetof(struct ciuki_credential, reserved), 60u},
    {"sizeof.ciuki_security_profile", sizeof(struct ciuki_security_profile), 112u},
    {"alignof.ciuki_security_profile", _Alignof(struct ciuki_security_profile), 4u},
    {"offsetof.ciuki_security_profile.version", __builtin_offsetof(struct ciuki_security_profile, version), 0u},
    {"offsetof.ciuki_security_profile.size", __builtin_offsetof(struct ciuki_security_profile, size), 4u},
    {"offsetof.ciuki_security_profile.uid", __builtin_offsetof(struct ciuki_security_profile, uid), 8u},
    {"offsetof.ciuki_security_profile.flags", __builtin_offsetof(struct ciuki_security_profile, flags), 12u},
    {"offsetof.ciuki_security_profile.volume_id_lo", __builtin_offsetof(struct ciuki_security_profile, volume_id_lo), 16u},
    {"offsetof.ciuki_security_profile.volume_id_hi", __builtin_offsetof(struct ciuki_security_profile, volume_id_hi), 20u},
    {"offsetof.ciuki_security_profile.owner_generation_lo", __builtin_offsetof(struct ciuki_security_profile, owner_generation_lo), 24u},
    {"offsetof.ciuki_security_profile.owner_generation_hi", __builtin_offsetof(struct ciuki_security_profile, owner_generation_hi), 28u},
    {"offsetof.ciuki_security_profile.owner_key_lo", __builtin_offsetof(struct ciuki_security_profile, owner_key_lo), 32u},
    {"offsetof.ciuki_security_profile.owner_key_hi", __builtin_offsetof(struct ciuki_security_profile, owner_key_hi), 36u},
    {"offsetof.ciuki_security_profile.path_bytes", __builtin_offsetof(struct ciuki_security_profile, path_bytes), 40u},
    {"offsetof.ciuki_security_profile.reserved", __builtin_offsetof(struct ciuki_security_profile, reserved), 44u},
    {"offsetof.ciuki_security_profile.path", __builtin_offsetof(struct ciuki_security_profile, path), 48u},
    {"sizeof.ciuki_security_args", sizeof(struct ciuki_security_args), 64u},
    {"alignof.ciuki_security_args", _Alignof(struct ciuki_security_args), 4u},
    {"offsetof.ciuki_security_args.version", __builtin_offsetof(struct ciuki_security_args, version), 0u},
    {"offsetof.ciuki_security_args.size", __builtin_offsetof(struct ciuki_security_args, size), 4u},
    {"offsetof.ciuki_security_args.operation", __builtin_offsetof(struct ciuki_security_args, operation), 8u},
    {"offsetof.ciuki_security_args.flags", __builtin_offsetof(struct ciuki_security_args, flags), 12u},
    {"offsetof.ciuki_security_args.credential_address", __builtin_offsetof(struct ciuki_security_args, credential_address), 16u},
    {"offsetof.ciuki_security_args.spawn_address", __builtin_offsetof(struct ciuki_security_args, spawn_address), 20u},
    {"offsetof.ciuki_security_args.session_id", __builtin_offsetof(struct ciuki_security_args, session_id), 24u},
    {"offsetof.ciuki_security_args.target_pid", __builtin_offsetof(struct ciuki_security_args, target_pid), 28u},
    {"offsetof.ciuki_security_args.endpoint_fd", __builtin_offsetof(struct ciuki_security_args, endpoint_fd), 32u},
    {"offsetof.ciuki_security_args.profile_address", __builtin_offsetof(struct ciuki_security_args, profile_address), 36u},
    {"offsetof.ciuki_security_args.output_address", __builtin_offsetof(struct ciuki_security_args, output_address), 40u},
    {"offsetof.ciuki_security_args.output_bytes", __builtin_offsetof(struct ciuki_security_args, output_bytes), 44u},
    {"offsetof.ciuki_security_args.result", __builtin_offsetof(struct ciuki_security_args, result), 48u},
    {"offsetof.ciuki_security_args.state", __builtin_offsetof(struct ciuki_security_args, state), 52u},
    {"offsetof.ciuki_security_args.reserved", __builtin_offsetof(struct ciuki_security_args, reserved), 56u},
    /* fx-bc-ax8 round 4: call 102 named pipes, record version 1. */
    {"constant.CIUKI_SYS_NPIPE", CIUKI_SYS_NPIPE, 102u},
    {"constant.CIUKI_SYS_SURFACE_REOPEN", CIUKI_SYS_SURFACE_REOPEN, 103u},
    /* fx-threadprio: call 104 native priorities; Win32 THREAD_PRIORITY_* values. */
    {"constant.CIUKI_SYS_PRIORITY", CIUKI_SYS_PRIORITY, 104u},
    {"constant.CIUKI_PRIORITY_GET", CIUKI_PRIORITY_GET, 0u},
    {"constant.CIUKI_PRIORITY_SET", CIUKI_PRIORITY_SET, 1u},
    {"constant.CIUKI_PRIORITY_PROCESS", CIUKI_PRIORITY_PROCESS, 0u},
    {"constant.CIUKI_PRIORITY_THREAD", CIUKI_PRIORITY_THREAD, 1u},
    {"constant.CIUKI_PRIORITY_NICE", CIUKI_PRIORITY_NICE, 0u},
    {"constant.CIUKI_PRIORITY_STEP", CIUKI_PRIORITY_STEP, 1u},
    {"constant.CIUKI_PRIORITY_GET_BIAS", CIUKI_PRIORITY_GET_BIAS, 32u},
    {"constant.CIUKI_PRIORITY_FRAME", CIUKI_PRIORITY_FRAME, 2u},
    {"constant.CIUKI_PRIORITY_FRAME_MAX_MS", CIUKI_PRIORITY_FRAME_MAX_MS, 100u},
    {"constant.CIUKI_NICE_MIN", (uint32_t)(CIUKI_NICE_MIN), 0xffffffecu},
    {"constant.CIUKI_NICE_MAX", CIUKI_NICE_MAX, 19u},
    {"constant.CIUKI_THREAD_PRIORITY_IDLE", (uint32_t)(CIUKI_THREAD_PRIORITY_IDLE), 0xfffffff1u},
    {"constant.CIUKI_THREAD_PRIORITY_LOWEST", (uint32_t)(CIUKI_THREAD_PRIORITY_LOWEST), 0xfffffffeu},
    {"constant.CIUKI_THREAD_PRIORITY_BELOW_NORMAL", (uint32_t)(CIUKI_THREAD_PRIORITY_BELOW_NORMAL), 0xffffffffu},
    {"constant.CIUKI_THREAD_PRIORITY_NORMAL", CIUKI_THREAD_PRIORITY_NORMAL, 0u},
    {"constant.CIUKI_THREAD_PRIORITY_ABOVE_NORMAL", CIUKI_THREAD_PRIORITY_ABOVE_NORMAL, 1u},
    {"constant.CIUKI_THREAD_PRIORITY_HIGHEST", CIUKI_THREAD_PRIORITY_HIGHEST, 2u},
    {"constant.CIUKI_THREAD_PRIORITY_TIME_CRITICAL", CIUKI_THREAD_PRIORITY_TIME_CRITICAL, 15u},
    {"constant.CIUKI_NPIPE_VERSION", CIUKI_NPIPE_VERSION, 1u},
    {"constant.CIUKI_NPIPE_NAME_MAX", CIUKI_NPIPE_NAME_MAX, 256u},
    {"constant.CIUKI_NPIPE_INSTANCES_MAX", CIUKI_NPIPE_INSTANCES_MAX, 255u},
    {"constant.CIUKI_NPIPE_RING_MAX", CIUKI_NPIPE_RING_MAX, 65536u},
    {"constant.CIUKI_NPIPE_MESSAGES_MAX", CIUKI_NPIPE_MESSAGES_MAX, 64u},
    {"constant.CIUKI_NPIPE_INBOUND", CIUKI_NPIPE_INBOUND, 1u},
    {"constant.CIUKI_NPIPE_OUTBOUND", CIUKI_NPIPE_OUTBOUND, 2u},
    {"constant.CIUKI_NPIPE_MESSAGE", CIUKI_NPIPE_MESSAGE, 4u},
    {"constant.CIUKI_NPIPE_READ_MESSAGE", CIUKI_NPIPE_READ_MESSAGE, 8u},
    {"constant.CIUKI_NPIPE_NOWAIT", CIUKI_NPIPE_NOWAIT, 16u},
    {"constant.CIUKI_NPIPE_FIRST", CIUKI_NPIPE_FIRST, 32u},
    {"constant.CIUKI_NPIPE_SERVER", CIUKI_NPIPE_SERVER, 64u},
    {"constant.CIUKI_NPIPE_CLOEXEC", CIUKI_NPIPE_CLOEXEC, 128u},
    {"constant.CIUKI_NPIPE_MORE", CIUKI_NPIPE_MORE, 256u},
    {"sizeof.ciuki_npipe_args", sizeof(struct ciuki_npipe_args), 72u},
    {"alignof.ciuki_npipe_args", _Alignof(struct ciuki_npipe_args), 4u},
    {"offsetof.ciuki_npipe_args.version", __builtin_offsetof(struct ciuki_npipe_args, version), 0u},
    {"offsetof.ciuki_npipe_args.size", __builtin_offsetof(struct ciuki_npipe_args, size), 4u},
    {"offsetof.ciuki_npipe_args.action", __builtin_offsetof(struct ciuki_npipe_args, action), 8u},
    {"offsetof.ciuki_npipe_args.fd", __builtin_offsetof(struct ciuki_npipe_args, fd), 12u},
    {"offsetof.ciuki_npipe_args.name", __builtin_offsetof(struct ciuki_npipe_args, name), 16u},
    {"offsetof.ciuki_npipe_args.name_bytes", __builtin_offsetof(struct ciuki_npipe_args, name_bytes), 20u},
    {"offsetof.ciuki_npipe_args.mode", __builtin_offsetof(struct ciuki_npipe_args, mode), 24u},
    {"offsetof.ciuki_npipe_args.instances", __builtin_offsetof(struct ciuki_npipe_args, instances), 28u},
    {"offsetof.ciuki_npipe_args.out_quota", __builtin_offsetof(struct ciuki_npipe_args, out_quota), 32u},
    {"offsetof.ciuki_npipe_args.in_quota", __builtin_offsetof(struct ciuki_npipe_args, in_quota), 36u},
    {"offsetof.ciuki_npipe_args.timeout", __builtin_offsetof(struct ciuki_npipe_args, timeout), 40u},
    {"offsetof.ciuki_npipe_args.buffer", __builtin_offsetof(struct ciuki_npipe_args, buffer), 44u},
    {"offsetof.ciuki_npipe_args.bytes", __builtin_offsetof(struct ciuki_npipe_args, bytes), 48u},
    {"offsetof.ciuki_npipe_args.result", __builtin_offsetof(struct ciuki_npipe_args, result), 52u},
    {"offsetof.ciuki_npipe_args.available", __builtin_offsetof(struct ciuki_npipe_args, available), 56u},
    {"offsetof.ciuki_npipe_args.message", __builtin_offsetof(struct ciuki_npipe_args, message), 60u},
    {"offsetof.ciuki_npipe_args.state", __builtin_offsetof(struct ciuki_npipe_args, state), 64u},
    {"offsetof.ciuki_npipe_args.cancel", __builtin_offsetof(struct ciuki_npipe_args, cancel), 68u},
    /* fx-gap61 w32r3: call 105 Win32 mailslots. */
    {"constant.CIUKI_SYS_MAILSLOT", CIUKI_SYS_MAILSLOT, 105u},
    {"constant.CIUKI_MAILSLOT_VERSION", CIUKI_MAILSLOT_VERSION, 1u},
    {"constant.CIUKI_MAILSLOT_NAME_MAX", CIUKI_MAILSLOT_NAME_MAX, 256u},
    {"constant.CIUKI_MAILSLOT_MESSAGE_MAX", CIUKI_MAILSLOT_MESSAGE_MAX, 65536u},
    {"constant.CIUKI_MAILSLOT_QUEUE_MAX", CIUKI_MAILSLOT_QUEUE_MAX, 256u},
    {"constant.CIUKI_MAILSLOT_PAGES_MAX", CIUKI_MAILSLOT_PAGES_MAX, 64u},
    {"constant.CIUKI_MAILSLOTS_MAX", CIUKI_MAILSLOTS_MAX, 64u},
    {"constant.CIUKI_MAILSLOT_NO_MESSAGE", CIUKI_MAILSLOT_NO_MESSAGE, 0xffffffffu},
    {"constant.CIUKI_MAILSLOT_WAIT_FOREVER", CIUKI_MAILSLOT_WAIT_FOREVER, 0xffffffffu},
    {"constant.CIUKI_MAILSLOT_CLOEXEC", CIUKI_MAILSLOT_CLOEXEC, 1u},
    {"constant.CIUKI_MAILSLOT_NOWAIT", CIUKI_MAILSLOT_NOWAIT, 2u},
    {"sizeof.ciuki_mailslot_args", sizeof(struct ciuki_mailslot_args), 60u},
    {"alignof.ciuki_mailslot_args", _Alignof(struct ciuki_mailslot_args), 4u},
    {"offsetof.ciuki_mailslot_args.version", __builtin_offsetof(struct ciuki_mailslot_args, version), 0u},
    {"offsetof.ciuki_mailslot_args.size", __builtin_offsetof(struct ciuki_mailslot_args, size), 4u},
    {"offsetof.ciuki_mailslot_args.action", __builtin_offsetof(struct ciuki_mailslot_args, action), 8u},
    {"offsetof.ciuki_mailslot_args.fd", __builtin_offsetof(struct ciuki_mailslot_args, fd), 12u},
    {"offsetof.ciuki_mailslot_args.name", __builtin_offsetof(struct ciuki_mailslot_args, name), 16u},
    {"offsetof.ciuki_mailslot_args.name_bytes", __builtin_offsetof(struct ciuki_mailslot_args, name_bytes), 20u},
    {"offsetof.ciuki_mailslot_args.mode", __builtin_offsetof(struct ciuki_mailslot_args, mode), 24u},
    {"offsetof.ciuki_mailslot_args.max_message", __builtin_offsetof(struct ciuki_mailslot_args, max_message), 28u},
    {"offsetof.ciuki_mailslot_args.timeout", __builtin_offsetof(struct ciuki_mailslot_args, timeout), 32u},
    {"offsetof.ciuki_mailslot_args.buffer", __builtin_offsetof(struct ciuki_mailslot_args, buffer), 36u},
    {"offsetof.ciuki_mailslot_args.bytes", __builtin_offsetof(struct ciuki_mailslot_args, bytes), 40u},
    {"offsetof.ciuki_mailslot_args.result", __builtin_offsetof(struct ciuki_mailslot_args, result), 44u},
    {"offsetof.ciuki_mailslot_args.next_size", __builtin_offsetof(struct ciuki_mailslot_args, next_size), 48u},
    {"offsetof.ciuki_mailslot_args.count", __builtin_offsetof(struct ciuki_mailslot_args, count), 52u},
    {"offsetof.ciuki_mailslot_args.cancel", __builtin_offsetof(struct ciuki_mailslot_args, cancel), 56u},

    {"constant.CIUKI_NET_INFO_CONFIG", CIUKI_NET_INFO_CONFIG, 0u},
    {"constant.CIUKI_NET_INFO_SOCKETS", CIUKI_NET_INFO_SOCKETS, 1u},
    {"constant.CIUKI_NET_SOCKET_CLOSED", CIUKI_NET_SOCKET_CLOSED, 0u},
    {"constant.CIUKI_NET_SOCKET_LISTEN", CIUKI_NET_SOCKET_LISTEN, 1u},
    {"constant.CIUKI_NET_SOCKET_CONNECTING", CIUKI_NET_SOCKET_CONNECTING, 2u},
    {"constant.CIUKI_NET_SOCKET_CONNECTED", CIUKI_NET_SOCKET_CONNECTED, 3u},
    {"constant.CIUKI_NET_SOCKET_CLOSE_WAIT", CIUKI_NET_SOCKET_CLOSE_WAIT, 4u},
    {"sizeof.ciuki_net_socket_info", sizeof(struct ciuki_net_socket_info), 24u},
    {"alignof.ciuki_net_socket_info", _Alignof(struct ciuki_net_socket_info), 4u},
    {"offsetof.ciuki_net_socket_info.pid", __builtin_offsetof(struct ciuki_net_socket_info, pid), 0u},
    {"offsetof.ciuki_net_socket_info.type", __builtin_offsetof(struct ciuki_net_socket_info, type), 4u},
    {"offsetof.ciuki_net_socket_info.state", __builtin_offsetof(struct ciuki_net_socket_info, state), 8u},
    {"offsetof.ciuki_net_socket_info.local_address", __builtin_offsetof(struct ciuki_net_socket_info, local_address), 12u},
    {"offsetof.ciuki_net_socket_info.local_port", __builtin_offsetof(struct ciuki_net_socket_info, local_port), 16u},
    {"offsetof.ciuki_net_socket_info.peer_port", __builtin_offsetof(struct ciuki_net_socket_info, peer_port), 18u},
    {"offsetof.ciuki_net_socket_info.peer_address", __builtin_offsetof(struct ciuki_net_socket_info, peer_address), 20u},
    {"sizeof.ciuki_net_socket_list", sizeof(struct ciuki_net_socket_list), 1168u},
    {"alignof.ciuki_net_socket_list", _Alignof(struct ciuki_net_socket_list), 4u},
    {"offsetof.ciuki_net_socket_list.version", __builtin_offsetof(struct ciuki_net_socket_list, version), 0u},
    {"offsetof.ciuki_net_socket_list.size", __builtin_offsetof(struct ciuki_net_socket_list, size), 4u},
    {"offsetof.ciuki_net_socket_list.count", __builtin_offsetof(struct ciuki_net_socket_list, count), 8u},
    {"offsetof.ciuki_net_socket_list.reserved", __builtin_offsetof(struct ciuki_net_socket_list, reserved), 12u},
    {"offsetof.ciuki_net_socket_list.sockets", __builtin_offsetof(struct ciuki_net_socket_list, sockets), 16u},
    {"constant.IPPROTO_ICMP", IPPROTO_ICMP, 1u},
    {"constant.IP_TTL", IP_TTL, 2u},
    {"constant.SOCK_NONBLOCK", SOCK_NONBLOCK, 2048u},
    {"constant.SOCK_CLOEXEC", SOCK_CLOEXEC, 524288u},
    {"constant.IPPROTO_IP", IPPROTO_IP, 0u},
    {"constant.IPPROTO_TCP", IPPROTO_TCP, 6u},
    {"constant.IPPROTO_UDP", IPPROTO_UDP, 17u},
    {"constant.SHUT_RD", SHUT_RD, 0u},
    {"constant.SHUT_WR", SHUT_WR, 1u},
    {"constant.SHUT_RDWR", SHUT_RDWR, 2u},
    {"constant.MSG_PEEK", MSG_PEEK, 2u},
    {"constant.MSG_OOB", MSG_OOB, 1u},
    {"constant.SO_OOBINLINE", SO_OOBINLINE, 10u},
    {"constant.SO_OOB_PENDING", SO_OOB_PENDING, 24u},
    {"constant.POLLPRI", POLLPRI, 2u},
    {"constant.MSG_DONTWAIT", MSG_DONTWAIT, 64u},
    {"constant.MSG_NOSIGNAL", MSG_NOSIGNAL, 16384u},
    {"constant.SOL_SOCKET", SOL_SOCKET, 1u},
    {"constant.SO_REUSEADDR", SO_REUSEADDR, 2u},
    {"constant.SO_TYPE", SO_TYPE, 3u},
    {"constant.SO_ERROR", SO_ERROR, 4u},
    {"constant.SO_BROADCAST", SO_BROADCAST, 6u},
    {"constant.SO_RCVTIMEO", SO_RCVTIMEO, 20u},
    {"constant.SO_SNDTIMEO", SO_SNDTIMEO, 21u},
    {"constant.TCP_NODELAY", TCP_NODELAY, 1u},
    {"constant.POLLIN", POLLIN, 1u},
    {"constant.POLLOUT", POLLOUT, 4u},
    {"constant.POLLERR", POLLERR, 8u},
    {"constant.POLLHUP", POLLHUP, 16u},
    {"constant.POLLNVAL", POLLNVAL, 32u},
    {"constant.CIUKI_NET_ABI_VERSION", CIUKI_NET_ABI_VERSION, 1u},
    {"constant.CIUKI_SOCKET_MAX", CIUKI_SOCKET_MAX, 48u},
    {"constant.CIUKI_SOCKET_PROCESS_MAX", CIUKI_SOCKET_PROCESS_MAX, 16u},
    {"constant.CIUKI_SOCKET_IO_MAX", CIUKI_SOCKET_IO_MAX, 32768u},
    {"constant.CIUKI_UDP_MAX", CIUKI_UDP_MAX, 1472u},
    {"constant.CIUKI_DNS_MAX", CIUKI_DNS_MAX, 4u},
    {"constant.CIUKI_SYS_SOCKET", CIUKI_SYS_SOCKET, 78u},
    {"constant.CIUKI_SYS_BIND", CIUKI_SYS_BIND, 79u},
    {"constant.CIUKI_SYS_CONNECT", CIUKI_SYS_CONNECT, 80u},
    {"constant.CIUKI_SYS_LISTEN", CIUKI_SYS_LISTEN, 81u},
    {"constant.CIUKI_SYS_ACCEPT", CIUKI_SYS_ACCEPT, 82u},
    {"constant.CIUKI_SYS_SENDTO", CIUKI_SYS_SENDTO, 83u},
    {"constant.CIUKI_SYS_RECVFROM", CIUKI_SYS_RECVFROM, 84u},
    {"constant.CIUKI_SYS_SHUTDOWN", CIUKI_SYS_SHUTDOWN, 85u},
    {"constant.CIUKI_SYS_SOCKNAME", CIUKI_SYS_SOCKNAME, 86u},
    {"constant.CIUKI_SYS_SOCKOPT", CIUKI_SYS_SOCKOPT, 87u},
    {"constant.CIUKI_SYS_POLL", CIUKI_SYS_POLL, 88u},
    {"constant.CIUKI_SYS_RESOLVE4", CIUKI_SYS_RESOLVE4, 89u},
    {"constant.CIUKI_SYS_NETCTL", CIUKI_SYS_NETCTL, 90u},
    {"constant.CIUKI_SYS_GETENTROPY", CIUKI_SYS_GETENTROPY, 91u},
    {"constant.CIUKI_ENTROPY_BOOTSTRAP", CIUKI_ENTROPY_BOOTSTRAP, 1u},
    {"constant.CIUKI_ENTROPY_BOOTSTRAP_BYTES", CIUKI_ENTROPY_BOOTSTRAP_BYTES, 28u},
    {"constant.CIUKI_SYS_TIME", CIUKI_SYS_TIME, 97u},
    {"sizeof.ciuki_sockaddr_in", sizeof(struct ciuki_sockaddr_in), 16u},
    {"alignof.ciuki_sockaddr_in", _Alignof(struct ciuki_sockaddr_in), 4u},
    {"offsetof.ciuki_sockaddr_in.family", __builtin_offsetof(struct ciuki_sockaddr_in, family), 0u},
    {"offsetof.ciuki_sockaddr_in.port", __builtin_offsetof(struct ciuki_sockaddr_in, port), 2u},
    {"offsetof.ciuki_sockaddr_in.address", __builtin_offsetof(struct ciuki_sockaddr_in, address), 4u},
    {"offsetof.ciuki_sockaddr_in.zero", __builtin_offsetof(struct ciuki_sockaddr_in, zero), 8u},
    {"sizeof.ciuki_socket_io", sizeof(struct ciuki_socket_io), 40u},
    {"alignof.ciuki_socket_io", _Alignof(struct ciuki_socket_io), 4u},
    {"offsetof.ciuki_socket_io.size", __builtin_offsetof(struct ciuki_socket_io, size), 0u},
    {"offsetof.ciuki_socket_io.version", __builtin_offsetof(struct ciuki_socket_io, version), 4u},
    {"offsetof.ciuki_socket_io.fd", __builtin_offsetof(struct ciuki_socket_io, fd), 8u},
    {"offsetof.ciuki_socket_io.buffer", __builtin_offsetof(struct ciuki_socket_io, buffer), 12u},
    {"offsetof.ciuki_socket_io.bytes", __builtin_offsetof(struct ciuki_socket_io, bytes), 16u},
    {"offsetof.ciuki_socket_io.flags", __builtin_offsetof(struct ciuki_socket_io, flags), 20u},
    {"offsetof.ciuki_socket_io.address", __builtin_offsetof(struct ciuki_socket_io, address), 24u},
    {"offsetof.ciuki_socket_io.address_length", __builtin_offsetof(struct ciuki_socket_io, address_length), 28u},
    {"offsetof.ciuki_socket_io.reserved", __builtin_offsetof(struct ciuki_socket_io, reserved), 32u},
    {"sizeof.ciuki_socket_option", sizeof(struct ciuki_socket_option), 40u},
    {"alignof.ciuki_socket_option", _Alignof(struct ciuki_socket_option), 4u},
    {"offsetof.ciuki_socket_option.size", __builtin_offsetof(struct ciuki_socket_option, size), 0u},
    {"offsetof.ciuki_socket_option.version", __builtin_offsetof(struct ciuki_socket_option, version), 4u},
    {"offsetof.ciuki_socket_option.fd", __builtin_offsetof(struct ciuki_socket_option, fd), 8u},
    {"offsetof.ciuki_socket_option.operation", __builtin_offsetof(struct ciuki_socket_option, operation), 12u},
    {"offsetof.ciuki_socket_option.level", __builtin_offsetof(struct ciuki_socket_option, level), 16u},
    {"offsetof.ciuki_socket_option.name", __builtin_offsetof(struct ciuki_socket_option, name), 20u},
    {"offsetof.ciuki_socket_option.value", __builtin_offsetof(struct ciuki_socket_option, value), 24u},
    {"offsetof.ciuki_socket_option.length", __builtin_offsetof(struct ciuki_socket_option, length), 28u},
    {"offsetof.ciuki_socket_option.reserved", __builtin_offsetof(struct ciuki_socket_option, reserved), 32u},
    {"sizeof.ciuki_pollfd", sizeof(struct ciuki_pollfd), 8u},
    {"alignof.ciuki_pollfd", _Alignof(struct ciuki_pollfd), 4u},
    {"offsetof.ciuki_pollfd.fd", __builtin_offsetof(struct ciuki_pollfd, fd), 0u},
    {"offsetof.ciuki_pollfd.events", __builtin_offsetof(struct ciuki_pollfd, events), 4u},
    {"offsetof.ciuki_pollfd.revents", __builtin_offsetof(struct ciuki_pollfd, revents), 6u},
    {"sizeof.ciuki_resolve4", sizeof(struct ciuki_resolve4), 32u},
    {"alignof.ciuki_resolve4", _Alignof(struct ciuki_resolve4), 4u},
    {"offsetof.ciuki_resolve4.size", __builtin_offsetof(struct ciuki_resolve4, size), 0u},
    {"offsetof.ciuki_resolve4.version", __builtin_offsetof(struct ciuki_resolve4, version), 4u},
    {"offsetof.ciuki_resolve4.name", __builtin_offsetof(struct ciuki_resolve4, name), 8u},
    {"offsetof.ciuki_resolve4.name_bytes", __builtin_offsetof(struct ciuki_resolve4, name_bytes), 12u},
    {"offsetof.ciuki_resolve4.address", __builtin_offsetof(struct ciuki_resolve4, address), 16u},
    {"offsetof.ciuki_resolve4.status", __builtin_offsetof(struct ciuki_resolve4, status), 20u},
    {"offsetof.ciuki_resolve4.reserved", __builtin_offsetof(struct ciuki_resolve4, reserved), 24u},
    {"sizeof.ciuki_netctl", sizeof(struct ciuki_netctl), 32u},
    {"alignof.ciuki_netctl", _Alignof(struct ciuki_netctl), 4u},
    {"offsetof.ciuki_netctl.size", __builtin_offsetof(struct ciuki_netctl, size), 0u},
    {"offsetof.ciuki_netctl.version", __builtin_offsetof(struct ciuki_netctl, version), 4u},
    {"offsetof.ciuki_netctl.operation", __builtin_offsetof(struct ciuki_netctl, operation), 8u},
    {"offsetof.ciuki_netctl.interface_id", __builtin_offsetof(struct ciuki_netctl, interface_id), 12u},
    {"offsetof.ciuki_netctl.authority_fd", __builtin_offsetof(struct ciuki_netctl, authority_fd), 16u},
    {"offsetof.ciuki_netctl.payload", __builtin_offsetof(struct ciuki_netctl, payload), 20u},
    {"offsetof.ciuki_netctl.payload_bytes", __builtin_offsetof(struct ciuki_netctl, payload_bytes), 24u},
    {"offsetof.ciuki_netctl.reserved", __builtin_offsetof(struct ciuki_netctl, reserved), 28u},
    {"sizeof.ciuki_w32_native_identity", sizeof(struct ciuki_w32_native_identity), 268u},
    {"alignof.ciuki_w32_native_identity", _Alignof(struct ciuki_w32_native_identity), 4u},
    {"offsetof.ciuki_w32_native_identity.pid", __builtin_offsetof(struct ciuki_w32_native_identity, pid), 0u},
    {"offsetof.ciuki_w32_native_identity.endpoint", __builtin_offsetof(struct ciuki_w32_native_identity, endpoint), 4u},
    {"offsetof.ciuki_w32_native_identity.path", __builtin_offsetof(struct ciuki_w32_native_identity, path), 8u},
    {"sizeof.ciuki_socket_timeval", sizeof(struct ciuki_socket_timeval), 16u},
    {"alignof.ciuki_socket_timeval", _Alignof(struct ciuki_socket_timeval), 4u},
    {"offsetof.ciuki_socket_timeval.seconds", __builtin_offsetof(struct ciuki_socket_timeval, seconds), 0u},
    {"offsetof.ciuki_socket_timeval.microseconds", __builtin_offsetof(struct ciuki_socket_timeval, microseconds), 8u},
    {"offsetof.ciuki_socket_timeval.zero", __builtin_offsetof(struct ciuki_socket_timeval, zero), 12u},

    /* f5-05B additive wire schema, literal offsets/values. */
    {"constant.W32_LOADER", W32_LOADER, 263u},
    {"constant.W32_WORD", W32_WORD, 264u},
    {"constant.W32_LDR_OPEN", W32_LDR_OPEN, 1u},
    {"constant.W32_LDR_IMAGE", W32_LDR_IMAGE, 2u},
    {"constant.W32_LDR_UNMAP", W32_LDR_UNMAP, 3u},
    {"constant.W32_LDR_HEADERS", W32_LDR_HEADERS, 4u},
    {"constant.W32_LDR_EXACT", W32_LDR_EXACT, 1u},
    {"constant.W32_LDR_BUILTIN", W32_LDR_BUILTIN, 2u},
    {"constant.W32_LDR_DATAFILE", W32_LDR_DATAFILE, 4u},
    {"constant.W32_LDR_CACHED", W32_LDR_CACHED, 8u},
    {"constant.W32_LDR_RELOCATED", W32_LDR_RELOCATED, 16u},
    {"sizeof.ciuki_w32_loader_args", sizeof(struct ciuki_w32_loader_args), 40u},
    {"alignof.ciuki_w32_loader_args", _Alignof(struct ciuki_w32_loader_args), 4u},
    {"offsetof.ciuki_w32_loader_args.header", __builtin_offsetof(struct ciuki_w32_loader_args, header), 0u},
    {"offsetof.ciuki_w32_loader_args.action", __builtin_offsetof(struct ciuki_w32_loader_args, action), 16u},
    {"offsetof.ciuki_w32_loader_args.path", __builtin_offsetof(struct ciuki_w32_loader_args, path), 20u},
    {"offsetof.ciuki_w32_loader_args.source", __builtin_offsetof(struct ciuki_w32_loader_args, source), 24u},
    {"offsetof.ciuki_w32_loader_args.bytes", __builtin_offsetof(struct ciuki_w32_loader_args, bytes), 28u},
    {"offsetof.ciuki_w32_loader_args.address", __builtin_offsetof(struct ciuki_w32_loader_args, address), 32u},
    {"offsetof.ciuki_w32_loader_args.flags", __builtin_offsetof(struct ciuki_w32_loader_args, flags), 36u},
    {"sizeof.ciuki_w32_word_args", sizeof(struct ciuki_w32_word_args), 32u},
    {"alignof.ciuki_w32_word_args", _Alignof(struct ciuki_w32_word_args), 4u},
    {"offsetof.ciuki_w32_word_args.header", __builtin_offsetof(struct ciuki_w32_word_args, header), 0u},
    {"offsetof.ciuki_w32_word_args.address", __builtin_offsetof(struct ciuki_w32_word_args, address), 16u},
    {"offsetof.ciuki_w32_word_args.expected", __builtin_offsetof(struct ciuki_w32_word_args, expected), 20u},
    {"offsetof.ciuki_w32_word_args.wake", __builtin_offsetof(struct ciuki_w32_word_args, wake), 24u},
    {"offsetof.ciuki_w32_word_args.reserved", __builtin_offsetof(struct ciuki_w32_word_args, reserved), 28u},
    /* f5-03a literal wire schema. */
    {"constant.CIUKI_CHANNEL_PIPE", CIUKI_CHANNEL_PIPE, 1u},
    {"constant.CIUKI_CHANNEL_FOCUS", CIUKI_CHANNEL_FOCUS, 2u},
    {"constant.CIUKI_CHANNEL_UNFOCUS", CIUKI_CHANNEL_UNFOCUS, 4u},
    {"constant.CIUKI_CHANNEL_INPUT", CIUKI_CHANNEL_INPUT, 8u},
    {"constant.CIUKI_CHANNEL_REPLY", CIUKI_CHANNEL_REPLY, 16u},
    {"constant.CIUKI_CHANNEL_NOTIFY", CIUKI_CHANNEL_NOTIFY, 32u},
    {"constant.CIUKI_SYS_W32", CIUKI_SYS_W32, 96u},
    {"constant.CIUKI_W32_VERSION", CIUKI_W32_VERSION, 1u},
    {"constant.CIUKI_W32_FS_INDEX", CIUKI_W32_FS_INDEX, 9u},
    {"constant.CIUKI_W32_FS_SELECTOR", CIUKI_W32_FS_SELECTOR, 75u},
    {"constant.CIUKI_W32_TEB_SIZE", CIUKI_W32_TEB_SIZE, 8192u},
    {"constant.CIUKI_W32_LOW", CIUKI_W32_LOW, 65536u},
    {"constant.CIUKI_W32_APP_LIMIT", CIUKI_W32_APP_LIMIT, 1879048192u},
    {"constant.CIUKI_W32_BUILTIN_LIMIT", CIUKI_W32_BUILTIN_LIMIT, 2147352576u},
    {"constant.CIUKI_W32_SHARED", CIUKI_W32_SHARED, 2147352576u},
    {"constant.CIUKI_W32_GATE", CIUKI_W32_GATE, 2147352832u},
    {"constant.CIUKI_W32_NT_GATE", CIUKI_W32_NT_GATE, 0x70001000u},
    {"constant.CIUKI_W32_NT_RETURN", CIUKI_W32_NT_RETURN, 0x70001010u},
    {"constant.CIUKI_W32_LIMIT", CIUKI_W32_LIMIT, 2147483648u},
    {"constant.CIUKI_W32_GRANULARITY", CIUKI_W32_GRANULARITY, 65536u},
    {"constant.W32_IDENTITY", W32_IDENTITY, 1u},
    {"constant.W32_COUNTER", W32_COUNTER, 2u},
    {"constant.W32_VM_ALLOC", W32_VM_ALLOC, 3u},
    {"constant.W32_VM_FREE", W32_VM_FREE, 4u},
    {"constant.W32_VM_PROTECT", W32_VM_PROTECT, 5u},
    {"constant.W32_VM_QUERY", W32_VM_QUERY, 6u},
    {"constant.W32_DISPATCHER", W32_DISPATCHER, 7u},
    {"constant.W32_CONTINUE", W32_CONTINUE, 8u},
    {"constant.W32_RAISE", W32_RAISE, 9u},
    {"constant.W32_THREAD", W32_THREAD, 10u},
    {"constant.W32_DIAGNOSTIC", W32_DIAGNOSTIC, 11u},
    {"constant.W32_MEM_COMMIT", W32_MEM_COMMIT, 4096u},
    {"constant.W32_MEM_RESERVE", W32_MEM_RESERVE, 8192u},
    {"constant.W32_MEM_DECOMMIT", W32_MEM_DECOMMIT, 16384u},
    {"constant.W32_MEM_RELEASE", W32_MEM_RELEASE, 32768u},
    {"constant.W32_MEM_FREE", W32_MEM_FREE, 65536u},
    {"constant.W32_MEM_PRIVATE", W32_MEM_PRIVATE, 131072u},
    {"constant.W32_MEM_MAPPED", W32_MEM_MAPPED, 262144u},
    {"constant.W32_MEM_IMAGE", W32_MEM_IMAGE, 16777216u},
    {"constant.W32_MEM_TOP_DOWN", W32_MEM_TOP_DOWN, 1048576u},
    {"constant.W32_PAGE_NOACCESS", W32_PAGE_NOACCESS, 1u},
    {"constant.W32_PAGE_READONLY", W32_PAGE_READONLY, 2u},
    {"constant.W32_PAGE_READWRITE", W32_PAGE_READWRITE, 4u},
    {"constant.W32_PAGE_WRITECOPY", W32_PAGE_WRITECOPY, 8u},
    {"constant.W32_PAGE_EXECUTE", W32_PAGE_EXECUTE, 16u},
    {"constant.W32_PAGE_EXECUTE_READ", W32_PAGE_EXECUTE_READ, 32u},
    {"constant.W32_PAGE_EXECUTE_READWRITE", W32_PAGE_EXECUTE_READWRITE, 64u},
    {"constant.W32_PAGE_EXECUTE_WRITECOPY", W32_PAGE_EXECUTE_WRITECOPY, 128u},
    {"constant.W32_PAGE_GUARD", W32_PAGE_GUARD, 256u},
    {"constant.W32_PAGE_NOCACHE", W32_PAGE_NOCACHE, 512u},
    {"constant.W32_STATUS_SUCCESS", W32_STATUS_SUCCESS, 0u},
    {"constant.W32_STATUS_UNSUCCESSFUL", W32_STATUS_UNSUCCESSFUL, 3221225473u},
    {"constant.W32_STATUS_NOT_IMPLEMENTED", W32_STATUS_NOT_IMPLEMENTED, 3221225474u},
    {"constant.W32_STATUS_ACCESS_VIOLATION", W32_STATUS_ACCESS_VIOLATION, 3221225477u},
    {"constant.W32_STATUS_INVALID_PARAMETER", W32_STATUS_INVALID_PARAMETER, 3221225485u},
    {"constant.W32_STATUS_NO_MEMORY", W32_STATUS_NO_MEMORY, 3221225495u},
    {"constant.W32_STATUS_CONFLICTING_ADDRESSES", W32_STATUS_CONFLICTING_ADDRESSES, 3221225496u},
    {"constant.W32_STATUS_ACCESS_DENIED", W32_STATUS_ACCESS_DENIED, 3221225506u},
    {"constant.W32_STATUS_OBJECT_NAME_NOT_FOUND", W32_STATUS_OBJECT_NAME_NOT_FOUND, 3221225524u},
    {"constant.W32_STATUS_INVALID_IMAGE_FORMAT", W32_STATUS_INVALID_IMAGE_FORMAT, 3221225595u},
    {"constant.W32_STATUS_DEVICE_BUSY", W32_STATUS_DEVICE_BUSY, 2147483665u},
    {"constant.W32_EXCEPTION_GUARD", W32_EXCEPTION_GUARD, 2147483649u},
    {"constant.W32_EXCEPTION_ALIGNMENT", W32_EXCEPTION_ALIGNMENT, 2147483650u},
    {"constant.W32_EXCEPTION_BREAKPOINT", W32_EXCEPTION_BREAKPOINT, 2147483651u},
    {"constant.W32_EXCEPTION_SINGLE_STEP", W32_EXCEPTION_SINGLE_STEP, 2147483652u},
    {"constant.W32_EXCEPTION_ILLEGAL", W32_EXCEPTION_ILLEGAL, 3221225501u},
    {"constant.W32_EXCEPTION_BOUNDS", W32_EXCEPTION_BOUNDS, 3221225612u},
    {"constant.W32_EXCEPTION_DIVIDE", W32_EXCEPTION_DIVIDE, 3221225620u},
    {"constant.W32_EXCEPTION_OVERFLOW", W32_EXCEPTION_OVERFLOW, 3221225621u},
    {"constant.W32_EXCEPTION_PRIVILEGED", W32_EXCEPTION_PRIVILEGED, 3221225622u},
    {"constant.W32_EXCEPTION_STACK", W32_EXCEPTION_STACK, 3221225725u},
    {"constant.W32_EXCEPTION_NONCONTINUABLE", W32_EXCEPTION_NONCONTINUABLE, 3221225509u},
    {"constant.W32_EXCEPTION_SSE", W32_EXCEPTION_SSE, 3221226164u},
    {"constant.W32_CONTEXT_FULL", W32_CONTEXT_FULL, 65543u},
    {"constant.W32_CONTEXT_FLOAT", W32_CONTEXT_FLOAT, 65544u},
    {"constant.W32_CONTEXT_EXTENDED", W32_CONTEXT_EXTENDED, 65568u},
    {"constant.W32_THREAD_RESERVATION", W32_THREAD_RESERVATION, 65536u},
    {"constant.W32_PIT_HZ", W32_PIT_HZ, 1193182u},
    {"constant.W32_PIT_DIVISOR", W32_PIT_DIVISOR, 1193u},
    {"offsetof.ciuki_w32_header.version", __builtin_offsetof(struct ciuki_w32_header, version), 0u},
    {"offsetof.ciuki_w32_header.size", __builtin_offsetof(struct ciuki_w32_header, size), 4u},
    {"offsetof.ciuki_w32_header.operation", __builtin_offsetof(struct ciuki_w32_header, operation), 8u},
    {"offsetof.ciuki_w32_header.reserved", __builtin_offsetof(struct ciuki_w32_header, reserved), 12u},
    {"sizeof.ciuki_w32_header", sizeof(struct ciuki_w32_header), 16u},
    {"alignof.ciuki_w32_header", _Alignof(struct ciuki_w32_header), 4u},
    {"offsetof.ciuki_w32_memory_info.base", __builtin_offsetof(struct ciuki_w32_memory_info, base), 0u},
    {"offsetof.ciuki_w32_memory_info.allocation_base", __builtin_offsetof(struct ciuki_w32_memory_info, allocation_base), 4u},
    {"offsetof.ciuki_w32_memory_info.allocation_protect", __builtin_offsetof(struct ciuki_w32_memory_info, allocation_protect), 8u},
    {"offsetof.ciuki_w32_memory_info.region_size", __builtin_offsetof(struct ciuki_w32_memory_info, region_size), 12u},
    {"offsetof.ciuki_w32_memory_info.state", __builtin_offsetof(struct ciuki_w32_memory_info, state), 16u},
    {"offsetof.ciuki_w32_memory_info.protect", __builtin_offsetof(struct ciuki_w32_memory_info, protect), 20u},
    {"offsetof.ciuki_w32_memory_info.type", __builtin_offsetof(struct ciuki_w32_memory_info, type), 24u},
    {"sizeof.ciuki_w32_memory_info", sizeof(struct ciuki_w32_memory_info), 28u},
    {"alignof.ciuki_w32_memory_info", _Alignof(struct ciuki_w32_memory_info), 4u},
    {"offsetof.ciuki_w32_vm.header", __builtin_offsetof(struct ciuki_w32_vm, header), 0u},
    {"offsetof.ciuki_w32_vm.address", __builtin_offsetof(struct ciuki_w32_vm, address), 16u},
    {"offsetof.ciuki_w32_vm.bytes", __builtin_offsetof(struct ciuki_w32_vm, bytes), 20u},
    {"offsetof.ciuki_w32_vm.flags", __builtin_offsetof(struct ciuki_w32_vm, flags), 24u},
    {"offsetof.ciuki_w32_vm.protect", __builtin_offsetof(struct ciuki_w32_vm, protect), 28u},
    {"offsetof.ciuki_w32_vm.old_protect", __builtin_offsetof(struct ciuki_w32_vm, old_protect), 32u},
    {"offsetof.ciuki_w32_vm.reserved", __builtin_offsetof(struct ciuki_w32_vm, reserved), 36u},
    {"sizeof.ciuki_w32_vm", sizeof(struct ciuki_w32_vm), 40u},
    {"alignof.ciuki_w32_vm", _Alignof(struct ciuki_w32_vm), 4u},
    {"offsetof.ciuki_w32_query.header", __builtin_offsetof(struct ciuki_w32_query, header), 0u},
    {"offsetof.ciuki_w32_query.address", __builtin_offsetof(struct ciuki_w32_query, address), 16u},
    {"offsetof.ciuki_w32_query.info", __builtin_offsetof(struct ciuki_w32_query, info), 20u},
    {"sizeof.ciuki_w32_query", sizeof(struct ciuki_w32_query), 48u},
    {"alignof.ciuki_w32_query", _Alignof(struct ciuki_w32_query), 4u},
    {"offsetof.ciuki_w32_identity.header", __builtin_offsetof(struct ciuki_w32_identity, header), 0u},
    {"offsetof.ciuki_w32_identity.major", __builtin_offsetof(struct ciuki_w32_identity, major), 16u},
    {"offsetof.ciuki_w32_identity.minor", __builtin_offsetof(struct ciuki_w32_identity, minor), 20u},
    {"offsetof.ciuki_w32_identity.build", __builtin_offsetof(struct ciuki_w32_identity, build), 24u},
    {"offsetof.ciuki_w32_identity.platform", __builtin_offsetof(struct ciuki_w32_identity, platform), 28u},
    {"offsetof.ciuki_w32_identity.get_version", __builtin_offsetof(struct ciuki_w32_identity, get_version), 32u},
    {"offsetof.ciuki_w32_identity.directx", __builtin_offsetof(struct ciuki_w32_identity, directx), 36u},
    {"offsetof.ciuki_w32_identity.cpu_features", __builtin_offsetof(struct ciuki_w32_identity, cpu_features), 40u},
    {"offsetof.ciuki_w32_identity.csd", __builtin_offsetof(struct ciuki_w32_identity, csd), 44u},
    {"sizeof.ciuki_w32_identity", sizeof(struct ciuki_w32_identity), 60u},
    {"alignof.ciuki_w32_identity", _Alignof(struct ciuki_w32_identity), 4u},
    {"offsetof.ciuki_w32_counter.header", __builtin_offsetof(struct ciuki_w32_counter, header), 0u},
    {"offsetof.ciuki_w32_counter.value_lo", __builtin_offsetof(struct ciuki_w32_counter, value_lo), 16u},
    {"offsetof.ciuki_w32_counter.value_hi", __builtin_offsetof(struct ciuki_w32_counter, value_hi), 20u},
    {"offsetof.ciuki_w32_counter.frequency_lo", __builtin_offsetof(struct ciuki_w32_counter, frequency_lo), 24u},
    {"offsetof.ciuki_w32_counter.frequency_hi", __builtin_offsetof(struct ciuki_w32_counter, frequency_hi), 28u},
    {"sizeof.ciuki_w32_counter", sizeof(struct ciuki_w32_counter), 32u},
    {"alignof.ciuki_w32_counter", _Alignof(struct ciuki_w32_counter), 4u},
    {"offsetof.ciuki_w32_dispatcher.header", __builtin_offsetof(struct ciuki_w32_dispatcher, header), 0u},
    {"offsetof.ciuki_w32_dispatcher.entry", __builtin_offsetof(struct ciuki_w32_dispatcher, entry), 16u},
    {"offsetof.ciuki_w32_dispatcher.reserved", __builtin_offsetof(struct ciuki_w32_dispatcher, reserved), 20u},
    {"sizeof.ciuki_w32_dispatcher", sizeof(struct ciuki_w32_dispatcher), 24u},
    {"alignof.ciuki_w32_dispatcher", _Alignof(struct ciuki_w32_dispatcher), 4u},
    {"offsetof.ciuki_w32_continue.header", __builtin_offsetof(struct ciuki_w32_continue, header), 0u},
    {"offsetof.ciuki_w32_continue.context", __builtin_offsetof(struct ciuki_w32_continue, context), 16u},
    {"offsetof.ciuki_w32_continue.reserved", __builtin_offsetof(struct ciuki_w32_continue, reserved), 20u},
    {"sizeof.ciuki_w32_continue", sizeof(struct ciuki_w32_continue), 24u},
    {"alignof.ciuki_w32_continue", _Alignof(struct ciuki_w32_continue), 4u},
    {"offsetof.ciuki_w32_raise.header", __builtin_offsetof(struct ciuki_w32_raise, header), 0u},
    {"offsetof.ciuki_w32_raise.exception", __builtin_offsetof(struct ciuki_w32_raise, exception), 16u},
    {"offsetof.ciuki_w32_raise.context", __builtin_offsetof(struct ciuki_w32_raise, context), 20u},
    {"sizeof.ciuki_w32_raise", sizeof(struct ciuki_w32_raise), 24u},
    {"alignof.ciuki_w32_raise", _Alignof(struct ciuki_w32_raise), 4u},
    {"offsetof.ciuki_w32_thread.header", __builtin_offsetof(struct ciuki_w32_thread, header), 0u},
    {"offsetof.ciuki_w32_thread.entry", __builtin_offsetof(struct ciuki_w32_thread, entry), 16u},
    {"offsetof.ciuki_w32_thread.argument", __builtin_offsetof(struct ciuki_w32_thread, argument), 20u},
    {"offsetof.ciuki_w32_thread.trampoline", __builtin_offsetof(struct ciuki_w32_thread, trampoline), 24u},
    {"offsetof.ciuki_w32_thread.stack_bytes", __builtin_offsetof(struct ciuki_w32_thread, stack_bytes), 28u},
    {"offsetof.ciuki_w32_thread.flags", __builtin_offsetof(struct ciuki_w32_thread, flags), 32u},
    {"offsetof.ciuki_w32_thread.tid", __builtin_offsetof(struct ciuki_w32_thread, tid), 36u},
    {"sizeof.ciuki_w32_thread", sizeof(struct ciuki_w32_thread), 40u},
    {"alignof.ciuki_w32_thread", _Alignof(struct ciuki_w32_thread), 4u},
    {"constant.CIUKI_W32_DIAG_UI", CIUKI_W32_DIAG_UI, 4u},
    {"constant.CIUKI_W32_UI_MESSAGE", CIUKI_W32_UI_MESSAGE, 1u},
    {"constant.CIUKI_W32_UI_DIALOG", CIUKI_W32_UI_DIALOG, 2u},
    {"constant.CIUKI_W32_UI_CREATE", CIUKI_W32_UI_CREATE, 3u},
    {"constant.CIUKI_W32_UI_SHOW", CIUKI_W32_UI_SHOW, 4u},
    {"constant.CIUKI_W32_UI_DESTROY", CIUKI_W32_UI_DESTROY, 5u},
    {"constant.CIUKI_W32_UI_RESULT", CIUKI_W32_UI_RESULT, 2147483648u},
    {"constant.CIUKI_W32_DIAG_PROTECT_TRACED", CIUKI_W32_DIAG_PROTECT_TRACED, 1u},
    {"constant.CIUKI_W32_DIAG_PROTECT_UNTRACED", CIUKI_W32_DIAG_PROTECT_UNTRACED, 2u},
    {"constant.CIUKI_W32_DIAG_TRACE", CIUKI_W32_DIAG_TRACE, 5u},
    {"constant.CIUKI_W32_TRACE_BEGIN", CIUKI_W32_TRACE_BEGIN, 1u},
    {"constant.CIUKI_W32_TRACE_END", CIUKI_W32_TRACE_END, 2u},
    {"constant.CIUKI_W32_TRACE_ENTER", CIUKI_W32_TRACE_ENTER, 3u},
    {"constant.CIUKI_W32_TRACE_LEAVE", CIUKI_W32_TRACE_LEAVE, 4u},
    {"constant.CIUKI_W32_TRACE_EXCEPTION", CIUKI_W32_TRACE_EXCEPTION, 5u},
    {"constant.CIUKI_W32_TRACE_HANDLER", CIUKI_W32_TRACE_HANDLER, 6u},
    {"constant.CIUKI_W32_TRACE_RESULT", CIUKI_W32_TRACE_RESULT, 7u},
    {"constant.CIUKI_W32_TRACE_GAP", CIUKI_W32_TRACE_GAP, 8u},
    {"constant.CIUKI_W32_TRACE_TRAP", CIUKI_W32_TRACE_TRAP, 9u},
    {"constant.CIUKI_W32_TRACE_CONTEXT", CIUKI_W32_TRACE_CONTEXT, 10u},
    {"constant.CIUKI_W32_TRACE_ON", CIUKI_W32_TRACE_ON, 1u},
    {"constant.CIUKI_W32_TRACE_OFF", CIUKI_W32_TRACE_OFF, 2u},
    {"constant.CIUKI_W32_TRACE_LIMIT", CIUKI_W32_TRACE_LIMIT, 4096u},
    {"sizeof.ciuki_w32_process_info", sizeof(struct ciuki_w32_process_info), 612u},
    {"alignof.ciuki_w32_process_info", _Alignof(struct ciuki_w32_process_info), 4u},
    {"offsetof.ciuki_w32_process_info.creation_time", __builtin_offsetof(struct ciuki_w32_process_info, creation_time), 0u},
    {"offsetof.ciuki_w32_process_info.exit_time", __builtin_offsetof(struct ciuki_w32_process_info, exit_time), 8u},
    {"offsetof.ciuki_w32_process_info.kernel_time", __builtin_offsetof(struct ciuki_w32_process_info, kernel_time), 16u},
    {"offsetof.ciuki_w32_process_info.user_time", __builtin_offsetof(struct ciuki_w32_process_info, user_time), 24u},
    {"offsetof.ciuki_w32_process_info.handles", __builtin_offsetof(struct ciuki_w32_process_info, handles), 32u},
    {"offsetof.ciuki_w32_process_info.image", __builtin_offsetof(struct ciuki_w32_process_info, image), 36u},
    {"sizeof.ciuki_w32_trace", sizeof(struct ciuki_w32_trace), 208u},
    {"alignof.ciuki_w32_trace", _Alignof(struct ciuki_w32_trace), 4u},
    {"offsetof.ciuki_w32_trace.event", __builtin_offsetof(struct ciuki_w32_trace, event), 0u},
    {"offsetof.ciuki_w32_trace.id", __builtin_offsetof(struct ciuki_w32_trace, id), 4u},
    {"offsetof.ciuki_w32_trace.module", __builtin_offsetof(struct ciuki_w32_trace, module), 8u},
    {"offsetof.ciuki_w32_trace.symbol", __builtin_offsetof(struct ciuki_w32_trace, symbol), 56u},
    {"offsetof.ciuki_w32_trace.value", __builtin_offsetof(struct ciuki_w32_trace, value), 120u},
    {"offsetof.ciuki_w32_ui_diagnostic.event", __builtin_offsetof(struct ciuki_w32_ui_diagnostic, event), 0u},
    {"offsetof.ciuki_w32_ui_diagnostic.hwnd", __builtin_offsetof(struct ciuki_w32_ui_diagnostic, hwnd), 4u},
    {"offsetof.ciuki_w32_ui_diagnostic.buttons", __builtin_offsetof(struct ciuki_w32_ui_diagnostic, buttons), 8u},
    {"offsetof.ciuki_w32_ui_diagnostic.result", __builtin_offsetof(struct ciuki_w32_ui_diagnostic, result), 12u},
    {"offsetof.ciuki_w32_ui_diagnostic.title", __builtin_offsetof(struct ciuki_w32_ui_diagnostic, title), 16u},
    {"offsetof.ciuki_w32_ui_diagnostic.text", __builtin_offsetof(struct ciuki_w32_ui_diagnostic, text), 48u},
    {"sizeof.ciuki_w32_ui_diagnostic", sizeof(struct ciuki_w32_ui_diagnostic), 208u},
    {"alignof.ciuki_w32_ui_diagnostic", _Alignof(struct ciuki_w32_ui_diagnostic), 4u},
    {"constant.CIUKI_W32_DIAG_PAINT", CIUKI_W32_DIAG_PAINT, 6u},
    {"constant.CIUKI_W32_PAINT_BEGIN", CIUKI_W32_PAINT_BEGIN, 1u},
    {"constant.CIUKI_W32_PAINT_PUBLISH", CIUKI_W32_PAINT_PUBLISH, 2u},
    {"constant.CIUKI_W32_PAINT_CANCEL", CIUKI_W32_PAINT_CANCEL, 3u},
    {"constant.CIUKI_W32_PAINT_DRAIN", CIUKI_W32_PAINT_DRAIN, 4u},
    {"constant.CIUKI_W32_PAINT_DISCARD", CIUKI_W32_PAINT_DISCARD, 5u},
    {"constant.CIUKI_W32_GDI_OTHER", CIUKI_W32_GDI_OTHER, 0u},
    {"constant.CIUKI_W32_GDI_CREATE", CIUKI_W32_GDI_CREATE, 1u},
    {"constant.CIUKI_W32_GDI_DELETE", CIUKI_W32_GDI_DELETE, 2u},
    {"constant.CIUKI_W32_GDI_FILL", CIUKI_W32_GDI_FILL, 3u},
    {"constant.CIUKI_W32_GDI_BLT", CIUKI_W32_GDI_BLT, 4u},
    {"constant.CIUKI_W32_GDI_STRETCH", CIUKI_W32_GDI_STRETCH, 5u},
    {"constant.CIUKI_W32_GDI_DIB", CIUKI_W32_GDI_DIB, 6u},
    {"constant.CIUKI_W32_GDI_SET", CIUKI_W32_GDI_SET, 7u},
    {"constant.CIUKI_W32_GDI_GET", CIUKI_W32_GDI_GET, 8u},
    {"constant.CIUKI_W32_GDI_MASK", CIUKI_W32_GDI_MASK, 9u},
    {"constant.CIUKI_W32_GDI_KEY", CIUKI_W32_GDI_KEY, 10u},
    {"constant.CIUKI_W32_GDI_ALPHA", CIUKI_W32_GDI_ALPHA, 11u},
    {"constant.CIUKI_W32_GDI_TEXT", CIUKI_W32_GDI_TEXT, 12u},
    {"constant.CIUKI_W32_GDI_PIXEL", CIUKI_W32_GDI_PIXEL, 13u},
    {"constant.CIUKI_W32_GDI_SURFACE", CIUKI_W32_GDI_SURFACE, 14u},
    {"constant.CIUKI_W32_SURF_NONE", CIUKI_W32_SURF_NONE, 0u},
    {"constant.CIUKI_W32_SURF_DIB", CIUKI_W32_SURF_DIB, 1u},
    {"constant.CIUKI_W32_SURF_SECTION", CIUKI_W32_SURF_SECTION, 2u},
    {"constant.CIUKI_W32_SURF_DDB", CIUKI_W32_SURF_DDB, 3u},
    {"constant.CIUKI_W32_SURF_MEMORY", CIUKI_W32_SURF_MEMORY, 4u},
    {"constant.CIUKI_W32_SURF_WINDOW", CIUKI_W32_SURF_WINDOW, 5u},
    {"constant.CIUKI_W32_SURF_PRIMARY", CIUKI_W32_SURF_PRIMARY, 6u},
    {"constant.CIUKI_W32_SURF_OFFSCREEN", CIUKI_W32_SURF_OFFSCREEN, 7u},
    {"constant.CIUKI_W32_SURF_DISPLAY", CIUKI_W32_SURF_DISPLAY, 8u},
    {"constant.CIUKI_W32_FMT_NONE", CIUKI_W32_FMT_NONE, 0u},
    {"constant.CIUKI_W32_FMT_INDEXED", CIUKI_W32_FMT_INDEXED, 1u},
    {"constant.CIUKI_W32_FMT_RGB555", CIUKI_W32_FMT_RGB555, 2u},
    {"constant.CIUKI_W32_FMT_RGB565", CIUKI_W32_FMT_RGB565, 3u},
    {"constant.CIUKI_W32_FMT_BGR24", CIUKI_W32_FMT_BGR24, 4u},
    {"constant.CIUKI_W32_FMT_BGRX32", CIUKI_W32_FMT_BGRX32, 5u},
    {"constant.CIUKI_W32_FMT_BITFIELDS", CIUKI_W32_FMT_BITFIELDS, 6u},
    {"sizeof.ciuki_w32_paint_call", sizeof(struct ciuki_w32_paint_call), 64u},
    {"alignof.ciuki_w32_paint_call", _Alignof(struct ciuki_w32_paint_call), 4u},
    {"offsetof.ciuki_w32_paint_call.sequence", __builtin_offsetof(struct ciuki_w32_paint_call, sequence), 0u},
    {"offsetof.ciuki_w32_paint_call.end", __builtin_offsetof(struct ciuki_w32_paint_call, end), 4u},
    {"offsetof.ciuki_w32_paint_call.kind", __builtin_offsetof(struct ciuki_w32_paint_call, kind), 8u},
    {"offsetof.ciuki_w32_paint_call.source", __builtin_offsetof(struct ciuki_w32_paint_call, source), 12u},
    {"offsetof.ciuki_w32_paint_call.target", __builtin_offsetof(struct ciuki_w32_paint_call, target), 16u},
    {"offsetof.ciuki_w32_paint_call.source_bpp", __builtin_offsetof(struct ciuki_w32_paint_call, source_bpp), 20u},
    {"offsetof.ciuki_w32_paint_call.target_bpp", __builtin_offsetof(struct ciuki_w32_paint_call, target_bpp), 24u},
    {"offsetof.ciuki_w32_paint_call.source_width", __builtin_offsetof(struct ciuki_w32_paint_call, source_width), 28u},
    {"offsetof.ciuki_w32_paint_call.source_height", __builtin_offsetof(struct ciuki_w32_paint_call, source_height), 32u},
    {"offsetof.ciuki_w32_paint_call.width", __builtin_offsetof(struct ciuki_w32_paint_call, width), 36u},
    {"offsetof.ciuki_w32_paint_call.height", __builtin_offsetof(struct ciuki_w32_paint_call, height), 40u},
    {"offsetof.ciuki_w32_paint_call.stretch", __builtin_offsetof(struct ciuki_w32_paint_call, stretch), 44u},
    {"offsetof.ciuki_w32_paint_call.rop", __builtin_offsetof(struct ciuki_w32_paint_call, rop), 48u},
    {"offsetof.ciuki_w32_paint_call.brush", __builtin_offsetof(struct ciuki_w32_paint_call, brush), 52u},
    {"offsetof.ciuki_w32_paint_call.clips", __builtin_offsetof(struct ciuki_w32_paint_call, clips), 56u},
    {"offsetof.ciuki_w32_paint_call.source_format", __builtin_offsetof(struct ciuki_w32_paint_call, source_format), 60u},
    {"offsetof.ciuki_w32_paint_call.target_format", __builtin_offsetof(struct ciuki_w32_paint_call, target_format), 62u},
    {"constant.CIUKI_W32_PAINT_SLOW_MS", CIUKI_W32_PAINT_SLOW_MS, 50u},
    {"constant.CIUKI_W32_PAINT_TOP", CIUKI_W32_PAINT_TOP, 8u},
    {"constant.CIUKI_W32_PAINT_SLOTS", CIUKI_W32_PAINT_SLOTS, 16u},
    {"constant.CIUKI_W32_PAINT_CLOCKS", CIUKI_W32_PAINT_CLOCKS, 2304u},
    {"sizeof.ciuki_w32_paint_clock", sizeof(struct ciuki_w32_paint_clock), 20u},
    {"alignof.ciuki_w32_paint_clock", _Alignof(struct ciuki_w32_paint_clock), 4u},
    {"offsetof.ciuki_w32_paint_clock.use_cycles", __builtin_offsetof(struct ciuki_w32_paint_clock, use_cycles), 0u},
    {"offsetof.ciuki_w32_paint_clock.user_ticks", __builtin_offsetof(struct ciuki_w32_paint_clock, user_ticks), 4u},
    {"offsetof.ciuki_w32_paint_clock.faults", __builtin_offsetof(struct ciuki_w32_paint_clock, faults), 8u},
    {"offsetof.ciuki_w32_paint_clock.read", __builtin_offsetof(struct ciuki_w32_paint_clock, read), 12u},
    {"offsetof.ciuki_w32_paint_clock.written", __builtin_offsetof(struct ciuki_w32_paint_clock, written), 16u},
    {"sizeof.ciuki_w32_paint_sample", sizeof(struct ciuki_w32_paint_sample), 88u},
    {"alignof.ciuki_w32_paint_sample", _Alignof(struct ciuki_w32_paint_sample), 4u},
    {"offsetof.ciuki_w32_paint_sample.call", __builtin_offsetof(struct ciuki_w32_paint_sample, call), 0u},
    {"offsetof.ciuki_w32_paint_sample.cycles_lo", __builtin_offsetof(struct ciuki_w32_paint_sample, cycles_lo), 64u},
    {"offsetof.ciuki_w32_paint_sample.cycles_hi", __builtin_offsetof(struct ciuki_w32_paint_sample, cycles_hi), 68u},
    {"offsetof.ciuki_w32_paint_sample.user_ticks", __builtin_offsetof(struct ciuki_w32_paint_sample, user_ticks), 72u},
    {"offsetof.ciuki_w32_paint_sample.faults", __builtin_offsetof(struct ciuki_w32_paint_sample, faults), 76u},
    {"offsetof.ciuki_w32_paint_sample.read", __builtin_offsetof(struct ciuki_w32_paint_sample, read), 80u},
    {"offsetof.ciuki_w32_paint_sample.written", __builtin_offsetof(struct ciuki_w32_paint_sample, written), 84u},
    {"sizeof.ciuki_w32_paint_total", sizeof(struct ciuki_w32_paint_total), 16u},
    {"alignof.ciuki_w32_paint_total", _Alignof(struct ciuki_w32_paint_total), 4u},
    {"offsetof.ciuki_w32_paint_total.count", __builtin_offsetof(struct ciuki_w32_paint_total, count), 0u},
    {"offsetof.ciuki_w32_paint_total.faults", __builtin_offsetof(struct ciuki_w32_paint_total, faults), 4u},
    {"offsetof.ciuki_w32_paint_total.cycles_lo", __builtin_offsetof(struct ciuki_w32_paint_total, cycles_lo), 8u},
    {"offsetof.ciuki_w32_paint_total.cycles_hi", __builtin_offsetof(struct ciuki_w32_paint_total, cycles_hi), 12u},
    {"sizeof.ciuki_w32_paint_batch", sizeof(struct ciuki_w32_paint_batch), 952u},
    {"alignof.ciuki_w32_paint_batch", _Alignof(struct ciuki_w32_paint_batch), 4u},
    {"offsetof.ciuki_w32_paint_batch.count", __builtin_offsetof(struct ciuki_w32_paint_batch, count), 0u},
    {"offsetof.ciuki_w32_paint_batch.dropped", __builtin_offsetof(struct ciuki_w32_paint_batch, dropped), 4u},
    {"offsetof.ciuki_w32_paint_batch.totals", __builtin_offsetof(struct ciuki_w32_paint_batch, totals), 8u},
    {"offsetof.ciuki_w32_paint_batch.top", __builtin_offsetof(struct ciuki_w32_paint_batch, top), 248u},
    {"sizeof.ciuki_w32_paint", sizeof(struct ciuki_w32_paint), 64u},
    {"alignof.ciuki_w32_paint", _Alignof(struct ciuki_w32_paint), 4u},
    {"offsetof.ciuki_w32_paint.action", __builtin_offsetof(struct ciuki_w32_paint, action), 0u},
    {"offsetof.ciuki_w32_paint.hwnd", __builtin_offsetof(struct ciuki_w32_paint, hwnd), 4u},
    {"offsetof.ciuki_w32_paint.wall_ms", __builtin_offsetof(struct ciuki_w32_paint, wall_ms), 8u},
    {"offsetof.ciuki_w32_paint.erase_count", __builtin_offsetof(struct ciuki_w32_paint, erase_count), 12u},
    {"offsetof.ciuki_w32_paint.erase_ms", __builtin_offsetof(struct ciuki_w32_paint, erase_ms), 16u},
    {"offsetof.ciuki_w32_paint.paint_count", __builtin_offsetof(struct ciuki_w32_paint, paint_count), 20u},
    {"offsetof.ciuki_w32_paint.paint_ms", __builtin_offsetof(struct ciuki_w32_paint, paint_ms), 24u},
    {"offsetof.ciuki_w32_paint.draw_count", __builtin_offsetof(struct ciuki_w32_paint, draw_count), 28u},
    {"offsetof.ciuki_w32_paint.draw_ms", __builtin_offsetof(struct ciuki_w32_paint, draw_ms), 32u},
    {"offsetof.ciuki_w32_paint.hold_ms", __builtin_offsetof(struct ciuki_w32_paint, hold_ms), 36u},
    {"offsetof.ciuki_w32_paint.vram_read_lo", __builtin_offsetof(struct ciuki_w32_paint, vram_read_lo), 40u},
    {"offsetof.ciuki_w32_paint.vram_read_hi", __builtin_offsetof(struct ciuki_w32_paint, vram_read_hi), 44u},
    {"offsetof.ciuki_w32_paint.invalidations", __builtin_offsetof(struct ciuki_w32_paint, invalidations), 48u},
    {"offsetof.ciuki_w32_paint.first_caller", __builtin_offsetof(struct ciuki_w32_paint, first_caller), 52u},
    {"offsetof.ciuki_w32_paint.last_caller", __builtin_offsetof(struct ciuki_w32_paint, last_caller), 56u},
    {"offsetof.ciuki_w32_paint.owner_tid", __builtin_offsetof(struct ciuki_w32_paint, owner_tid), 60u},
    {"offsetof.ciuki_w32_diagnostic.header", __builtin_offsetof(struct ciuki_w32_diagnostic, header), 0u},
    {"offsetof.ciuki_w32_diagnostic.kind", __builtin_offsetof(struct ciuki_w32_diagnostic, kind), 16u},
    {"offsetof.ciuki_w32_diagnostic.pid", __builtin_offsetof(struct ciuki_w32_diagnostic, pid), 20u},
    {"offsetof.ciuki_w32_diagnostic.tid", __builtin_offsetof(struct ciuki_w32_diagnostic, tid), 24u},
    {"offsetof.ciuki_w32_diagnostic.status", __builtin_offsetof(struct ciuki_w32_diagnostic, status), 28u},
    {"offsetof.ciuki_w32_diagnostic.payload", __builtin_offsetof(struct ciuki_w32_diagnostic, payload), 32u},
    {"sizeof.ciuki_w32_diagnostic", sizeof(struct ciuki_w32_diagnostic), 240u},
    {"alignof.ciuki_w32_diagnostic", _Alignof(struct ciuki_w32_diagnostic), 4u},
    {"offsetof.ciuki_w32_exception.code", __builtin_offsetof(struct ciuki_w32_exception, code), 0u},
    {"offsetof.ciuki_w32_exception.flags", __builtin_offsetof(struct ciuki_w32_exception, flags), 4u},
    {"offsetof.ciuki_w32_exception.chain", __builtin_offsetof(struct ciuki_w32_exception, chain), 8u},
    {"offsetof.ciuki_w32_exception.address", __builtin_offsetof(struct ciuki_w32_exception, address), 12u},
    {"offsetof.ciuki_w32_exception.count", __builtin_offsetof(struct ciuki_w32_exception, count), 16u},
    {"offsetof.ciuki_w32_exception.information", __builtin_offsetof(struct ciuki_w32_exception, information), 20u},
    {"sizeof.ciuki_w32_exception", sizeof(struct ciuki_w32_exception), 80u},
    {"alignof.ciuki_w32_exception", _Alignof(struct ciuki_w32_exception), 4u},
    {"offsetof.ciuki_w32_float.control", __builtin_offsetof(struct ciuki_w32_float, control), 0u},
    {"offsetof.ciuki_w32_float.status", __builtin_offsetof(struct ciuki_w32_float, status), 4u},
    {"offsetof.ciuki_w32_float.tag", __builtin_offsetof(struct ciuki_w32_float, tag), 8u},
    {"offsetof.ciuki_w32_float.error_offset", __builtin_offsetof(struct ciuki_w32_float, error_offset), 12u},
    {"offsetof.ciuki_w32_float.error_selector", __builtin_offsetof(struct ciuki_w32_float, error_selector), 16u},
    {"offsetof.ciuki_w32_float.data_offset", __builtin_offsetof(struct ciuki_w32_float, data_offset), 20u},
    {"offsetof.ciuki_w32_float.data_selector", __builtin_offsetof(struct ciuki_w32_float, data_selector), 24u},
    {"offsetof.ciuki_w32_float.registers", __builtin_offsetof(struct ciuki_w32_float, registers), 28u},
    {"offsetof.ciuki_w32_float.cr0_npx", __builtin_offsetof(struct ciuki_w32_float, cr0_npx), 108u},
    {"sizeof.ciuki_w32_float", sizeof(struct ciuki_w32_float), 112u},
    {"alignof.ciuki_w32_float", _Alignof(struct ciuki_w32_float), 4u},
    {"offsetof.ciuki_w32_context.flags", __builtin_offsetof(struct ciuki_w32_context, flags), 0u},
    {"offsetof.ciuki_w32_context.debug", __builtin_offsetof(struct ciuki_w32_context, debug), 4u},
    {"offsetof.ciuki_w32_context.floating", __builtin_offsetof(struct ciuki_w32_context, floating), 28u},
    {"offsetof.ciuki_w32_context.gs", __builtin_offsetof(struct ciuki_w32_context, gs), 140u},
    {"offsetof.ciuki_w32_context.fs", __builtin_offsetof(struct ciuki_w32_context, fs), 144u},
    {"offsetof.ciuki_w32_context.es", __builtin_offsetof(struct ciuki_w32_context, es), 148u},
    {"offsetof.ciuki_w32_context.ds", __builtin_offsetof(struct ciuki_w32_context, ds), 152u},
    {"offsetof.ciuki_w32_context.edi", __builtin_offsetof(struct ciuki_w32_context, edi), 156u},
    {"offsetof.ciuki_w32_context.esi", __builtin_offsetof(struct ciuki_w32_context, esi), 160u},
    {"offsetof.ciuki_w32_context.ebx", __builtin_offsetof(struct ciuki_w32_context, ebx), 164u},
    {"offsetof.ciuki_w32_context.edx", __builtin_offsetof(struct ciuki_w32_context, edx), 168u},
    {"offsetof.ciuki_w32_context.ecx", __builtin_offsetof(struct ciuki_w32_context, ecx), 172u},
    {"offsetof.ciuki_w32_context.eax", __builtin_offsetof(struct ciuki_w32_context, eax), 176u},
    {"offsetof.ciuki_w32_context.ebp", __builtin_offsetof(struct ciuki_w32_context, ebp), 180u},
    {"offsetof.ciuki_w32_context.eip", __builtin_offsetof(struct ciuki_w32_context, eip), 184u},
    {"offsetof.ciuki_w32_context.cs", __builtin_offsetof(struct ciuki_w32_context, cs), 188u},
    {"offsetof.ciuki_w32_context.eflags", __builtin_offsetof(struct ciuki_w32_context, eflags), 192u},
    {"offsetof.ciuki_w32_context.esp", __builtin_offsetof(struct ciuki_w32_context, esp), 196u},
    {"offsetof.ciuki_w32_context.ss", __builtin_offsetof(struct ciuki_w32_context, ss), 200u},
    {"offsetof.ciuki_w32_context.extended", __builtin_offsetof(struct ciuki_w32_context, extended), 204u},
    {"sizeof.ciuki_w32_context", sizeof(struct ciuki_w32_context), 716u},
    {"alignof.ciuki_w32_context", _Alignof(struct ciuki_w32_context), 4u},
    {"offsetof.ciuki_w32_teb.exception_list", __builtin_offsetof(struct ciuki_w32_teb, exception_list), 0u},
    {"offsetof.ciuki_w32_teb.stack_base", __builtin_offsetof(struct ciuki_w32_teb, stack_base), 4u},
    {"offsetof.ciuki_w32_teb.stack_limit", __builtin_offsetof(struct ciuki_w32_teb, stack_limit), 8u},
    {"offsetof.ciuki_w32_teb.subsystem_tib", __builtin_offsetof(struct ciuki_w32_teb, subsystem_tib), 12u},
    {"offsetof.ciuki_w32_teb.fiber", __builtin_offsetof(struct ciuki_w32_teb, fiber), 16u},
    {"offsetof.ciuki_w32_teb.arbitrary", __builtin_offsetof(struct ciuki_w32_teb, arbitrary), 20u},
    {"offsetof.ciuki_w32_teb.self", __builtin_offsetof(struct ciuki_w32_teb, self), 24u},
    {"offsetof.ciuki_w32_teb.environment", __builtin_offsetof(struct ciuki_w32_teb, environment), 28u},
    {"offsetof.ciuki_w32_teb.pid", __builtin_offsetof(struct ciuki_w32_teb, pid), 32u},
    {"offsetof.ciuki_w32_teb.tid", __builtin_offsetof(struct ciuki_w32_teb, tid), 36u},
    {"offsetof.ciuki_w32_teb.rpc", __builtin_offsetof(struct ciuki_w32_teb, rpc), 40u},
    {"offsetof.ciuki_w32_teb.static_tls", __builtin_offsetof(struct ciuki_w32_teb, static_tls), 44u},
    {"offsetof.ciuki_w32_teb.peb", __builtin_offsetof(struct ciuki_w32_teb, peb), 48u},
    {"offsetof.ciuki_w32_teb.last_error", __builtin_offsetof(struct ciuki_w32_teb, last_error), 52u},
    {"offsetof.ciuki_w32_teb.private1", __builtin_offsetof(struct ciuki_w32_teb, private1), 56u},
    {"offsetof.ciuki_w32_teb.tls_slots", __builtin_offsetof(struct ciuki_w32_teb, tls_slots), 3600u},
    {"offsetof.ciuki_w32_teb.private2", __builtin_offsetof(struct ciuki_w32_teb, private2), 3856u},
    {"sizeof.ciuki_w32_teb", sizeof(struct ciuki_w32_teb), 8192u},
    {"alignof.ciuki_w32_teb", _Alignof(struct ciuki_w32_teb), 4u},
    {"offsetof.ciuki_w32_parameters.version", __builtin_offsetof(struct ciuki_w32_parameters, version), 0u},
    {"offsetof.ciuki_w32_parameters.size", __builtin_offsetof(struct ciuki_w32_parameters, size), 4u},
    {"offsetof.ciuki_w32_parameters.image_path", __builtin_offsetof(struct ciuki_w32_parameters, image_path), 8u},
    {"offsetof.ciuki_w32_parameters.command_line", __builtin_offsetof(struct ciuki_w32_parameters, command_line), 12u},
    {"offsetof.ciuki_w32_parameters.directory", __builtin_offsetof(struct ciuki_w32_parameters, directory), 16u},
    {"offsetof.ciuki_w32_parameters.environment", __builtin_offsetof(struct ciuki_w32_parameters, environment), 20u},
    {"sizeof.ciuki_w32_parameters", sizeof(struct ciuki_w32_parameters), 24u},
    {"alignof.ciuki_w32_parameters", _Alignof(struct ciuki_w32_parameters), 4u},
    {"offsetof.ciuki_w32_shared.sequence", __builtin_offsetof(struct ciuki_w32_shared, sequence), 0u},
    {"offsetof.ciuki_w32_shared.tick", __builtin_offsetof(struct ciuki_w32_shared, tick), 4u},
    {"offsetof.ciuki_w32_shared.interrupt_lo", __builtin_offsetof(struct ciuki_w32_shared, interrupt_lo), 8u},
    {"offsetof.ciuki_w32_shared.interrupt_hi", __builtin_offsetof(struct ciuki_w32_shared, interrupt_hi), 12u},
    {"offsetof.ciuki_w32_shared.system_lo", __builtin_offsetof(struct ciuki_w32_shared, system_lo), 16u},
    {"offsetof.ciuki_w32_shared.system_hi", __builtin_offsetof(struct ciuki_w32_shared, system_hi), 20u},
    {"sizeof.ciuki_w32_shared", sizeof(struct ciuki_w32_shared), 24u},
    {"alignof.ciuki_w32_shared", _Alignof(struct ciuki_w32_shared), 4u},
    /* fx-safedisc round 5: KUSER_SHARED_DATA.TickCount at 0x7FFE0320. */
    {"constant.CIUKI_W32_SHARED_TICK_COUNT", CIUKI_W32_SHARED_TICK_COUNT, 800u},
    {"offsetof.ciuki_w32_ksystem_time.low", __builtin_offsetof(struct ciuki_w32_ksystem_time, low), 0u},
    {"offsetof.ciuki_w32_ksystem_time.high1", __builtin_offsetof(struct ciuki_w32_ksystem_time, high1), 4u},
    {"offsetof.ciuki_w32_ksystem_time.high2", __builtin_offsetof(struct ciuki_w32_ksystem_time, high2), 8u},
    {"sizeof.ciuki_w32_ksystem_time", sizeof(struct ciuki_w32_ksystem_time), 12u},
    {"alignof.ciuki_w32_ksystem_time", _Alignof(struct ciuki_w32_ksystem_time), 4u},
    /* fx-safedisc round 6: Windows XP KUSER_SHARED_DATA layout and the moved private block. */
    {"constant.CIUKI_W32_SHARED_PRIVATE", CIUKI_W32_SHARED_PRIVATE, 3840u},
    {"constant.CIUKI_W32_KUSER_TICK_MULTIPLIER", CIUKI_W32_KUSER_TICK_MULTIPLIER, 16777216u},
    {"constant.CIUKI_W32_KUSER_NT_MAJOR", CIUKI_W32_KUSER_NT_MAJOR, 5u},
    {"constant.CIUKI_W32_KUSER_NT_MINOR", CIUKI_W32_KUSER_NT_MINOR, 1u},
    {"constant.CIUKI_W32_KUSER_SIZE", CIUKI_W32_KUSER_SIZE, 824u},
    {"offsetof.ciuki_w32_kuser.tick_count_low", __builtin_offsetof(struct ciuki_w32_kuser, tick_count_low), 0u},
    {"offsetof.ciuki_w32_kuser.tick_count_multiplier", __builtin_offsetof(struct ciuki_w32_kuser, tick_count_multiplier), 4u},
    {"offsetof.ciuki_w32_kuser.interrupt_time", __builtin_offsetof(struct ciuki_w32_kuser, interrupt_time), 8u},
    {"offsetof.ciuki_w32_kuser.system_time", __builtin_offsetof(struct ciuki_w32_kuser, system_time), 20u},
    {"offsetof.ciuki_w32_kuser.time_zone_bias", __builtin_offsetof(struct ciuki_w32_kuser, time_zone_bias), 32u},
    {"offsetof.ciuki_w32_kuser.image_number_low", __builtin_offsetof(struct ciuki_w32_kuser, image_number_low), 44u},
    {"offsetof.ciuki_w32_kuser.image_number_high", __builtin_offsetof(struct ciuki_w32_kuser, image_number_high), 46u},
    {"offsetof.ciuki_w32_kuser.nt_system_root", __builtin_offsetof(struct ciuki_w32_kuser, nt_system_root), 48u},
    {"offsetof.ciuki_w32_kuser.max_stack_trace_depth", __builtin_offsetof(struct ciuki_w32_kuser, max_stack_trace_depth), 568u},
    {"offsetof.ciuki_w32_kuser.crypto_exponent", __builtin_offsetof(struct ciuki_w32_kuser, crypto_exponent), 572u},
    {"offsetof.ciuki_w32_kuser.time_zone_id", __builtin_offsetof(struct ciuki_w32_kuser, time_zone_id), 576u},
    {"offsetof.ciuki_w32_kuser.reserved2", __builtin_offsetof(struct ciuki_w32_kuser, reserved2), 580u},
    {"offsetof.ciuki_w32_kuser.nt_product_type", __builtin_offsetof(struct ciuki_w32_kuser, nt_product_type), 612u},
    {"offsetof.ciuki_w32_kuser.product_type_is_valid", __builtin_offsetof(struct ciuki_w32_kuser, product_type_is_valid), 616u},
    {"offsetof.ciuki_w32_kuser.pad0", __builtin_offsetof(struct ciuki_w32_kuser, pad0), 617u},
    {"offsetof.ciuki_w32_kuser.nt_major_version", __builtin_offsetof(struct ciuki_w32_kuser, nt_major_version), 620u},
    {"offsetof.ciuki_w32_kuser.nt_minor_version", __builtin_offsetof(struct ciuki_w32_kuser, nt_minor_version), 624u},
    {"offsetof.ciuki_w32_kuser.processor_features", __builtin_offsetof(struct ciuki_w32_kuser, processor_features), 628u},
    {"offsetof.ciuki_w32_kuser.reserved1", __builtin_offsetof(struct ciuki_w32_kuser, reserved1), 692u},
    {"offsetof.ciuki_w32_kuser.reserved3", __builtin_offsetof(struct ciuki_w32_kuser, reserved3), 696u},
    {"offsetof.ciuki_w32_kuser.time_slip", __builtin_offsetof(struct ciuki_w32_kuser, time_slip), 700u},
    {"offsetof.ciuki_w32_kuser.alternative_architecture", __builtin_offsetof(struct ciuki_w32_kuser, alternative_architecture), 704u},
    {"offsetof.ciuki_w32_kuser.pad1", __builtin_offsetof(struct ciuki_w32_kuser, pad1), 708u},
    {"offsetof.ciuki_w32_kuser.system_expiration_date_lo", __builtin_offsetof(struct ciuki_w32_kuser, system_expiration_date_lo), 712u},
    {"offsetof.ciuki_w32_kuser.system_expiration_date_hi", __builtin_offsetof(struct ciuki_w32_kuser, system_expiration_date_hi), 716u},
    {"offsetof.ciuki_w32_kuser.suite_mask", __builtin_offsetof(struct ciuki_w32_kuser, suite_mask), 720u},
    {"offsetof.ciuki_w32_kuser.kd_debugger_enabled", __builtin_offsetof(struct ciuki_w32_kuser, kd_debugger_enabled), 724u},
    {"offsetof.ciuki_w32_kuser.nx_support_policy", __builtin_offsetof(struct ciuki_w32_kuser, nx_support_policy), 725u},
    {"offsetof.ciuki_w32_kuser.pad2", __builtin_offsetof(struct ciuki_w32_kuser, pad2), 726u},
    {"offsetof.ciuki_w32_kuser.active_console_id", __builtin_offsetof(struct ciuki_w32_kuser, active_console_id), 728u},
    {"offsetof.ciuki_w32_kuser.dismount_count", __builtin_offsetof(struct ciuki_w32_kuser, dismount_count), 732u},
    {"offsetof.ciuki_w32_kuser.com_plus_package", __builtin_offsetof(struct ciuki_w32_kuser, com_plus_package), 736u},
    {"offsetof.ciuki_w32_kuser.last_system_rit_event_tick_count", __builtin_offsetof(struct ciuki_w32_kuser, last_system_rit_event_tick_count), 740u},
    {"offsetof.ciuki_w32_kuser.number_of_physical_pages", __builtin_offsetof(struct ciuki_w32_kuser, number_of_physical_pages), 744u},
    {"offsetof.ciuki_w32_kuser.safe_boot_mode", __builtin_offsetof(struct ciuki_w32_kuser, safe_boot_mode), 748u},
    {"offsetof.ciuki_w32_kuser.pad3", __builtin_offsetof(struct ciuki_w32_kuser, pad3), 749u},
    {"offsetof.ciuki_w32_kuser.trace_logging", __builtin_offsetof(struct ciuki_w32_kuser, trace_logging), 752u},
    {"offsetof.ciuki_w32_kuser.pad4", __builtin_offsetof(struct ciuki_w32_kuser, pad4), 756u},
    {"offsetof.ciuki_w32_kuser.test_ret_instruction_lo", __builtin_offsetof(struct ciuki_w32_kuser, test_ret_instruction_lo), 760u},
    {"offsetof.ciuki_w32_kuser.test_ret_instruction_hi", __builtin_offsetof(struct ciuki_w32_kuser, test_ret_instruction_hi), 764u},
    {"offsetof.ciuki_w32_kuser.system_call", __builtin_offsetof(struct ciuki_w32_kuser, system_call), 768u},
    {"offsetof.ciuki_w32_kuser.system_call_return", __builtin_offsetof(struct ciuki_w32_kuser, system_call_return), 772u},
    {"offsetof.ciuki_w32_kuser.system_call_pad", __builtin_offsetof(struct ciuki_w32_kuser, system_call_pad), 776u},
    {"offsetof.ciuki_w32_kuser.tick_count", __builtin_offsetof(struct ciuki_w32_kuser, tick_count), 800u},
    {"offsetof.ciuki_w32_kuser.tick_count_pad", __builtin_offsetof(struct ciuki_w32_kuser, tick_count_pad), 812u},
    {"offsetof.ciuki_w32_kuser.cookie", __builtin_offsetof(struct ciuki_w32_kuser, cookie), 816u},
    {"offsetof.ciuki_w32_kuser.pad5", __builtin_offsetof(struct ciuki_w32_kuser, pad5), 820u},
    {"sizeof.ciuki_w32_kuser", sizeof(struct ciuki_w32_kuser), 824u},
    {"alignof.ciuki_w32_kuser", _Alignof(struct ciuki_w32_kuser), 4u},
    /* fx-q3msg: per-process queue status page. */
    {"constant.CIUKI_W32_QUEUE_STATUS", CIUKI_W32_QUEUE_STATUS, 2147356672u},
    {"constant.CIUKI_W32_QUEUE_VERSION", CIUKI_W32_QUEUE_VERSION, 1u},
    {"constant.CIUKI_W32_QUEUE_THREADS", CIUKI_W32_QUEUE_THREADS, 64u},
    {"constant.CIUKI_W32_QUEUE_DESKTOP", CIUKI_W32_QUEUE_DESKTOP, 1u},
    {"constant.CIUKI_W32_QUEUE_LEASE", CIUKI_W32_QUEUE_LEASE, 2u},
    {"constant.CIUKI_W32_QUEUE_IDLE", CIUKI_W32_QUEUE_IDLE, 4u},
    {"constant.CIUKI_W32_QUEUE_LEASE_COVER", CIUKI_W32_QUEUE_LEASE_COVER, 8u},
    {"constant.CIUKI_W32_QUEUE_SESSION", CIUKI_W32_QUEUE_SESSION, 1u},
    {"offsetof.ciuki_w32_queue_thread.tid", __builtin_offsetof(struct ciuki_w32_queue_thread, tid), 0u},
    {"offsetof.ciuki_w32_queue_thread.sequence", __builtin_offsetof(struct ciuki_w32_queue_thread, sequence), 4u},
    {"offsetof.ciuki_w32_queue_thread.queued", __builtin_offsetof(struct ciuki_w32_queue_thread, queued), 8u},
    {"offsetof.ciuki_w32_queue_thread.synthetic", __builtin_offsetof(struct ciuki_w32_queue_thread, synthetic), 12u},
    {"offsetof.ciuki_w32_queue_thread.changed", __builtin_offsetof(struct ciuki_w32_queue_thread, changed), 16u},
    {"offsetof.ciuki_w32_queue_thread.services", __builtin_offsetof(struct ciuki_w32_queue_thread, services), 20u},
    {"offsetof.ciuki_w32_queue_thread.reserved0", __builtin_offsetof(struct ciuki_w32_queue_thread, reserved0), 24u},
    {"offsetof.ciuki_w32_queue_thread.reserved1", __builtin_offsetof(struct ciuki_w32_queue_thread, reserved1), 28u},
    {"sizeof.ciuki_w32_queue_thread", sizeof(struct ciuki_w32_queue_thread), 32u},
    {"alignof.ciuki_w32_queue_thread", _Alignof(struct ciuki_w32_queue_thread), 4u},
    {"offsetof.ciuki_w32_queue_status.version", __builtin_offsetof(struct ciuki_w32_queue_status, version), 0u},
    {"offsetof.ciuki_w32_queue_status.sequence", __builtin_offsetof(struct ciuki_w32_queue_status, sequence), 4u},
    {"offsetof.ciuki_w32_queue_status.flags", __builtin_offsetof(struct ciuki_w32_queue_status, flags), 8u},
    {"offsetof.ciuki_w32_queue_status.desktop", __builtin_offsetof(struct ciuki_w32_queue_status, desktop), 12u},
    {"offsetof.ciuki_w32_queue_status.reserved", __builtin_offsetof(struct ciuki_w32_queue_status, reserved), 16u},
    {"offsetof.ciuki_w32_queue_status.threads", __builtin_offsetof(struct ciuki_w32_queue_status, threads), 32u},
    {"sizeof.ciuki_w32_queue_status", sizeof(struct ciuki_w32_queue_status), 2080u},
    {"alignof.ciuki_w32_queue_status", _Alignof(struct ciuki_w32_queue_status), 4u},
    {"constant.CIUKI_W32_QUEUE_CURSOR", CIUKI_W32_QUEUE_CURSOR, 2080u},
    {"offsetof.ciuki_w32_queue_cursor.sequence", __builtin_offsetof(struct ciuki_w32_queue_cursor, sequence), 0u},
    {"offsetof.ciuki_w32_queue_cursor.armed", __builtin_offsetof(struct ciuki_w32_queue_cursor, armed), 4u},
    {"offsetof.ciuki_w32_queue_cursor.window", __builtin_offsetof(struct ciuki_w32_queue_cursor, window), 8u},
    {"offsetof.ciuki_w32_queue_cursor.x", __builtin_offsetof(struct ciuki_w32_queue_cursor, x), 12u},
    {"offsetof.ciuki_w32_queue_cursor.y", __builtin_offsetof(struct ciuki_w32_queue_cursor, y), 16u},
    {"sizeof.ciuki_w32_queue_cursor", sizeof(struct ciuki_w32_queue_cursor), 20u},
    {"alignof.ciuki_w32_queue_cursor", _Alignof(struct ciuki_w32_queue_cursor), 4u},
    /* f5-12B2: complete copied CD-media wire contract (f5-22 integration). */
    {"constant.CIUKI_MEDIA_CD_VERSION", CIUKI_MEDIA_CD_VERSION, 1u},
    {"constant.MEDIA_CD_STATE", MEDIA_CD_STATE, 19728u},
    {"constant.MEDIA_CD_INFO", MEDIA_CD_INFO, 19729u},
    {"constant.MEDIA_CD_TOC", MEDIA_CD_TOC, 19730u},
    {"constant.MEDIA_CD_READ_AUDIO", MEDIA_CD_READ_AUDIO, 19731u},
    {"constant.MEDIA_CD_TRAY", MEDIA_CD_TRAY, 19732u},
    {"constant.MEDIA_CD_PLAY", MEDIA_CD_PLAY, 19733u},
    {"constant.MEDIA_CD_PAUSE", MEDIA_CD_PAUSE, 19734u},
    {"constant.MEDIA_CD_POSITION", MEDIA_CD_POSITION, 19735u},
    {"constant.CIUKI_CD_SECTOR_BYTES", CIUKI_CD_SECTOR_BYTES, 2352u},
    {"constant.CIUKI_CD_FRAMES_PER_SECOND", CIUKI_CD_FRAMES_PER_SECOND, 75u},
    {"constant.CIUKI_CD_READ_MAX_SECTORS", CIUKI_CD_READ_MAX_SECTORS, 27u},
    {"constant.CIUKI_CD_TRACKS_MAX", CIUKI_CD_TRACKS_MAX, 99u},
    {"constant.CIUKI_CD_NO_MEDIUM", CIUKI_CD_NO_MEDIUM, 0u},
    {"constant.CIUKI_CD_NOT_READY", CIUKI_CD_NOT_READY, 1u},
    {"constant.CIUKI_CD_READY", CIUKI_CD_READY, 2u},
    {"constant.CIUKI_CD_CAP_AUDIO_PLAY", CIUKI_CD_CAP_AUDIO_PLAY, 1u},
    {"constant.CIUKI_CD_CAP_CDDA_READ", CIUKI_CD_CAP_CDDA_READ, 2u},
    {"constant.CIUKI_CD_CAP_CDDA_ACCURATE", CIUKI_CD_CAP_CDDA_ACCURATE, 4u},
    {"constant.CIUKI_CD_CAP_EJECT", CIUKI_CD_CAP_EJECT, 8u},
    {"constant.CIUKI_CD_CAP_SEPARATE_VOLUME", CIUKI_CD_CAP_SEPARATE_VOLUME, 16u},
    {"constant.CIUKI_CD_CAP_REPORTED", CIUKI_CD_CAP_REPORTED, 32u},
    {"constant.CIUKI_CD_CAP_PACKET_DMA", CIUKI_CD_CAP_PACKET_DMA, 64u},
    {"constant.CIUKI_CD_AUDIO_INVALID", CIUKI_CD_AUDIO_INVALID, 0u},
    {"constant.CIUKI_CD_AUDIO_PLAYING", CIUKI_CD_AUDIO_PLAYING, 17u},
    {"constant.CIUKI_CD_AUDIO_PAUSED", CIUKI_CD_AUDIO_PAUSED, 18u},
    {"constant.CIUKI_CD_AUDIO_COMPLETED", CIUKI_CD_AUDIO_COMPLETED, 19u},
    {"constant.CIUKI_CD_AUDIO_ERROR", CIUKI_CD_AUDIO_ERROR, 20u},
    {"constant.CIUKI_CD_AUDIO_NONE", CIUKI_CD_AUDIO_NONE, 21u},
    {"constant.CIUKI_CD_TRAY_OPEN", CIUKI_CD_TRAY_OPEN, 1u},
    {"constant.CIUKI_CD_TRAY_CLOSE", CIUKI_CD_TRAY_CLOSE, 2u},
    {"constant.CIUKI_CD_ACTION_PAUSE", CIUKI_CD_ACTION_PAUSE, 0u},
    {"constant.CIUKI_CD_ACTION_RESUME", CIUKI_CD_ACTION_RESUME, 1u},
    {"constant.CIUKI_CD_ACTION_STOP", CIUKI_CD_ACTION_STOP, 2u},
    {"sizeof.ciuki_media_cd_state", sizeof(struct ciuki_media_cd_state), 48u},
    {"alignof.ciuki_media_cd_state", _Alignof(struct ciuki_media_cd_state), 4u},
    {"offsetof.ciuki_media_cd_state.version", __builtin_offsetof(struct ciuki_media_cd_state, version), 0u},
    {"offsetof.ciuki_media_cd_state.size", __builtin_offsetof(struct ciuki_media_cd_state, size), 4u},
    {"offsetof.ciuki_media_cd_state.slot", __builtin_offsetof(struct ciuki_media_cd_state, slot), 8u},
    {"offsetof.ciuki_media_cd_state.present", __builtin_offsetof(struct ciuki_media_cd_state, present), 12u},
    {"offsetof.ciuki_media_cd_state.state", __builtin_offsetof(struct ciuki_media_cd_state, state), 16u},
    {"offsetof.ciuki_media_cd_state.generation", __builtin_offsetof(struct ciuki_media_cd_state, generation), 20u},
    {"offsetof.ciuki_media_cd_state.audio_ready", __builtin_offsetof(struct ciuki_media_cd_state, audio_ready), 24u},
    {"offsetof.ciuki_media_cd_state.mounted", __builtin_offsetof(struct ciuki_media_cd_state, mounted), 28u},
    {"offsetof.ciuki_media_cd_state.drive", __builtin_offsetof(struct ciuki_media_cd_state, drive), 32u},
    {"offsetof.ciuki_media_cd_state.fault", __builtin_offsetof(struct ciuki_media_cd_state, fault), 36u},
    {"offsetof.ciuki_media_cd_state.letter", __builtin_offsetof(struct ciuki_media_cd_state, letter), 40u},
    {"offsetof.ciuki_media_cd_state.reserved", __builtin_offsetof(struct ciuki_media_cd_state, reserved), 44u},
    {"sizeof.ciuki_media_cd_info", sizeof(struct ciuki_media_cd_info), 76u},
    {"alignof.ciuki_media_cd_info", _Alignof(struct ciuki_media_cd_info), 4u},
    {"offsetof.ciuki_media_cd_info.version", __builtin_offsetof(struct ciuki_media_cd_info, version), 0u},
    {"offsetof.ciuki_media_cd_info.size", __builtin_offsetof(struct ciuki_media_cd_info, size), 4u},
    {"offsetof.ciuki_media_cd_info.slot", __builtin_offsetof(struct ciuki_media_cd_info, slot), 8u},
    {"offsetof.ciuki_media_cd_info.generation", __builtin_offsetof(struct ciuki_media_cd_info, generation), 12u},
    {"offsetof.ciuki_media_cd_info.capabilities", __builtin_offsetof(struct ciuki_media_cd_info, capabilities), 16u},
    {"offsetof.ciuki_media_cd_info.volume_levels", __builtin_offsetof(struct ciuki_media_cd_info, volume_levels), 20u},
    {"offsetof.ciuki_media_cd_info.packet_bytes", __builtin_offsetof(struct ciuki_media_cd_info, packet_bytes), 24u},
    {"offsetof.ciuki_media_cd_info.max_read_sectors", __builtin_offsetof(struct ciuki_media_cd_info, max_read_sectors), 28u},
    {"offsetof.ciuki_media_cd_info.model", __builtin_offsetof(struct ciuki_media_cd_info, model), 32u},
    {"offsetof.ciuki_media_cd_info.reserved", __builtin_offsetof(struct ciuki_media_cd_info, reserved), 73u},
    {"sizeof.ciuki_media_cd_track", sizeof(struct ciuki_media_cd_track), 8u},
    {"alignof.ciuki_media_cd_track", _Alignof(struct ciuki_media_cd_track), 4u},
    {"offsetof.ciuki_media_cd_track.number", __builtin_offsetof(struct ciuki_media_cd_track, number), 0u},
    {"offsetof.ciuki_media_cd_track.control", __builtin_offsetof(struct ciuki_media_cd_track, control), 1u},
    {"offsetof.ciuki_media_cd_track.adr", __builtin_offsetof(struct ciuki_media_cd_track, adr), 2u},
    {"offsetof.ciuki_media_cd_track.reserved", __builtin_offsetof(struct ciuki_media_cd_track, reserved), 3u},
    {"offsetof.ciuki_media_cd_track.start_lba", __builtin_offsetof(struct ciuki_media_cd_track, start_lba), 4u},
    {"sizeof.ciuki_media_cd_toc", sizeof(struct ciuki_media_cd_toc), 824u},
    {"alignof.ciuki_media_cd_toc", _Alignof(struct ciuki_media_cd_toc), 4u},
    {"offsetof.ciuki_media_cd_toc.version", __builtin_offsetof(struct ciuki_media_cd_toc, version), 0u},
    {"offsetof.ciuki_media_cd_toc.size", __builtin_offsetof(struct ciuki_media_cd_toc, size), 4u},
    {"offsetof.ciuki_media_cd_toc.slot", __builtin_offsetof(struct ciuki_media_cd_toc, slot), 8u},
    {"offsetof.ciuki_media_cd_toc.generation", __builtin_offsetof(struct ciuki_media_cd_toc, generation), 12u},
    {"offsetof.ciuki_media_cd_toc.first", __builtin_offsetof(struct ciuki_media_cd_toc, first), 16u},
    {"offsetof.ciuki_media_cd_toc.last", __builtin_offsetof(struct ciuki_media_cd_toc, last), 20u},
    {"offsetof.ciuki_media_cd_toc.count", __builtin_offsetof(struct ciuki_media_cd_toc, count), 24u},
    {"offsetof.ciuki_media_cd_toc.leadout_lba", __builtin_offsetof(struct ciuki_media_cd_toc, leadout_lba), 28u},
    {"offsetof.ciuki_media_cd_toc.tracks", __builtin_offsetof(struct ciuki_media_cd_toc, tracks), 32u},
    {"sizeof.ciuki_media_cd_read", sizeof(struct ciuki_media_cd_read), 32u},
    {"alignof.ciuki_media_cd_read", _Alignof(struct ciuki_media_cd_read), 4u},
    {"offsetof.ciuki_media_cd_read.version", __builtin_offsetof(struct ciuki_media_cd_read, version), 0u},
    {"offsetof.ciuki_media_cd_read.size", __builtin_offsetof(struct ciuki_media_cd_read, size), 4u},
    {"offsetof.ciuki_media_cd_read.slot", __builtin_offsetof(struct ciuki_media_cd_read, slot), 8u},
    {"offsetof.ciuki_media_cd_read.generation", __builtin_offsetof(struct ciuki_media_cd_read, generation), 12u},
    {"offsetof.ciuki_media_cd_read.lba", __builtin_offsetof(struct ciuki_media_cd_read, lba), 16u},
    {"offsetof.ciuki_media_cd_read.sectors", __builtin_offsetof(struct ciuki_media_cd_read, sectors), 20u},
    {"offsetof.ciuki_media_cd_read.buffer", __builtin_offsetof(struct ciuki_media_cd_read, buffer), 24u},
    {"offsetof.ciuki_media_cd_read.done", __builtin_offsetof(struct ciuki_media_cd_read, done), 28u},
    {"sizeof.ciuki_media_cd_tray", sizeof(struct ciuki_media_cd_tray), 20u},
    {"alignof.ciuki_media_cd_tray", _Alignof(struct ciuki_media_cd_tray), 4u},
    {"offsetof.ciuki_media_cd_tray.version", __builtin_offsetof(struct ciuki_media_cd_tray, version), 0u},
    {"offsetof.ciuki_media_cd_tray.size", __builtin_offsetof(struct ciuki_media_cd_tray, size), 4u},
    {"offsetof.ciuki_media_cd_tray.slot", __builtin_offsetof(struct ciuki_media_cd_tray, slot), 8u},
    {"offsetof.ciuki_media_cd_tray.generation", __builtin_offsetof(struct ciuki_media_cd_tray, generation), 12u},
    {"offsetof.ciuki_media_cd_tray.action", __builtin_offsetof(struct ciuki_media_cd_tray, action), 16u},
    {"sizeof.ciuki_media_cd_play", sizeof(struct ciuki_media_cd_play), 24u},
    {"alignof.ciuki_media_cd_play", _Alignof(struct ciuki_media_cd_play), 4u},
    {"offsetof.ciuki_media_cd_play.version", __builtin_offsetof(struct ciuki_media_cd_play, version), 0u},
    {"offsetof.ciuki_media_cd_play.size", __builtin_offsetof(struct ciuki_media_cd_play, size), 4u},
    {"offsetof.ciuki_media_cd_play.slot", __builtin_offsetof(struct ciuki_media_cd_play, slot), 8u},
    {"offsetof.ciuki_media_cd_play.generation", __builtin_offsetof(struct ciuki_media_cd_play, generation), 12u},
    {"offsetof.ciuki_media_cd_play.start_lba", __builtin_offsetof(struct ciuki_media_cd_play, start_lba), 16u},
    {"offsetof.ciuki_media_cd_play.end_lba", __builtin_offsetof(struct ciuki_media_cd_play, end_lba), 20u},
    {"sizeof.ciuki_media_cd_pause", sizeof(struct ciuki_media_cd_pause), 24u},
    {"alignof.ciuki_media_cd_pause", _Alignof(struct ciuki_media_cd_pause), 4u},
    {"offsetof.ciuki_media_cd_pause.version", __builtin_offsetof(struct ciuki_media_cd_pause, version), 0u},
    {"offsetof.ciuki_media_cd_pause.size", __builtin_offsetof(struct ciuki_media_cd_pause, size), 4u},
    {"offsetof.ciuki_media_cd_pause.slot", __builtin_offsetof(struct ciuki_media_cd_pause, slot), 8u},
    {"offsetof.ciuki_media_cd_pause.generation", __builtin_offsetof(struct ciuki_media_cd_pause, generation), 12u},
    {"offsetof.ciuki_media_cd_pause.action", __builtin_offsetof(struct ciuki_media_cd_pause, action), 16u},
    {"offsetof.ciuki_media_cd_pause.reserved", __builtin_offsetof(struct ciuki_media_cd_pause, reserved), 20u},
    {"sizeof.ciuki_media_cd_position", sizeof(struct ciuki_media_cd_position), 48u},
    {"alignof.ciuki_media_cd_position", _Alignof(struct ciuki_media_cd_position), 4u},
    {"offsetof.ciuki_media_cd_position.version", __builtin_offsetof(struct ciuki_media_cd_position, version), 0u},
    {"offsetof.ciuki_media_cd_position.size", __builtin_offsetof(struct ciuki_media_cd_position, size), 4u},
    {"offsetof.ciuki_media_cd_position.slot", __builtin_offsetof(struct ciuki_media_cd_position, slot), 8u},
    {"offsetof.ciuki_media_cd_position.generation", __builtin_offsetof(struct ciuki_media_cd_position, generation), 12u},
    {"offsetof.ciuki_media_cd_position.audio_status", __builtin_offsetof(struct ciuki_media_cd_position, audio_status), 16u},
    {"offsetof.ciuki_media_cd_position.track", __builtin_offsetof(struct ciuki_media_cd_position, track), 20u},
    {"offsetof.ciuki_media_cd_position.index", __builtin_offsetof(struct ciuki_media_cd_position, index), 24u},
    {"offsetof.ciuki_media_cd_position.absolute_lba", __builtin_offsetof(struct ciuki_media_cd_position, absolute_lba), 28u},
    {"offsetof.ciuki_media_cd_position.relative_lba", __builtin_offsetof(struct ciuki_media_cd_position, relative_lba), 32u},
    {"offsetof.ciuki_media_cd_position.reserved", __builtin_offsetof(struct ciuki_media_cd_position, reserved), 36u},
    /* fx-safedisc: MEDIA_CD_SCSI read-only pass-through for WNASPI32. */
    {"constant.MEDIA_CD_REMOVAL", MEDIA_CD_REMOVAL, 19754u},
    {"constant.MEDIA_CD_CLASS_PACKET", MEDIA_CD_CLASS_PACKET, 19755u},
    {"constant.MEDIA_CD_EJECTION", MEDIA_CD_EJECTION, 19756u},
    {"constant.MEDIA_CD_MCN", MEDIA_CD_MCN, 19757u},
    {"constant.CIUKI_CD_CLASS_SPEED_PERSIST", CIUKI_CD_CLASS_SPEED_PERSIST, 1u},
    {"constant.MEDIA_CD_POLICY", MEDIA_CD_POLICY, 19758u},
    {"sizeof.ciuki_media_cd_policy", sizeof(struct ciuki_media_cd_policy), 20u},
    {"alignof.ciuki_media_cd_policy", _Alignof(struct ciuki_media_cd_policy), 4u},
    {"offsetof.ciuki_media_cd_policy.version", __builtin_offsetof(struct ciuki_media_cd_policy, version), 0u},
    {"offsetof.ciuki_media_cd_policy.size", __builtin_offsetof(struct ciuki_media_cd_policy, size), 4u},
    {"offsetof.ciuki_media_cd_policy.slot", __builtin_offsetof(struct ciuki_media_cd_policy, slot), 8u},
    {"offsetof.ciuki_media_cd_policy.operation", __builtin_offsetof(struct ciuki_media_cd_policy, operation), 12u},
    {"offsetof.ciuki_media_cd_policy.flags", __builtin_offsetof(struct ciuki_media_cd_policy, flags), 16u},
    {"constant.MEDIA_CD_SCSI", MEDIA_CD_SCSI, 19753u},
    {"constant.CIUKI_CD_SCSI_CDB_MAX", CIUKI_CD_SCSI_CDB_MAX, 16u},
    {"constant.CIUKI_CD_SCSI_SENSE_MAX", CIUKI_CD_SCSI_SENSE_MAX, 18u},
    {"constant.CIUKI_CD_SCSI_MAX_BYTES", CIUKI_CD_SCSI_MAX_BYTES, 65536u},
    {"constant.CIUKI_CD_SCSI_GOOD", CIUKI_CD_SCSI_GOOD, 0u},
    {"constant.CIUKI_CD_SCSI_CHECK_CONDITION", CIUKI_CD_SCSI_CHECK_CONDITION, 2u},
    /* fx-safedisc round 4: the data direction of an administrator's command. */
    {"constant.CIUKI_CD_SCSI_DATA_IN", CIUKI_CD_SCSI_DATA_IN, 0u},
    {"constant.CIUKI_CD_SCSI_DATA_OUT", CIUKI_CD_SCSI_DATA_OUT, 1u},
    /* fx-safedisc round 2: the per-process channel budget's burst (F6) and
     * the overrun count (F2); the record grows from 76 to 80 bytes before
     * its first release. */
    {"sizeof.ciuki_media_cd_scsi", sizeof(struct ciuki_media_cd_scsi), 84u},
    {"alignof.ciuki_media_cd_scsi", _Alignof(struct ciuki_media_cd_scsi), 4u},
    {"offsetof.ciuki_media_cd_scsi.version", __builtin_offsetof(struct ciuki_media_cd_scsi, version), 0u},
    {"offsetof.ciuki_media_cd_scsi.size", __builtin_offsetof(struct ciuki_media_cd_scsi, size), 4u},
    {"offsetof.ciuki_media_cd_scsi.slot", __builtin_offsetof(struct ciuki_media_cd_scsi, slot), 8u},
    {"offsetof.ciuki_media_cd_scsi.generation", __builtin_offsetof(struct ciuki_media_cd_scsi, generation), 12u},
    {"offsetof.ciuki_media_cd_scsi.cdb_length", __builtin_offsetof(struct ciuki_media_cd_scsi, cdb_length), 16u},
    {"offsetof.ciuki_media_cd_scsi.cdb", __builtin_offsetof(struct ciuki_media_cd_scsi, cdb), 20u},
    {"offsetof.ciuki_media_cd_scsi.buffer", __builtin_offsetof(struct ciuki_media_cd_scsi, buffer), 36u},
    {"offsetof.ciuki_media_cd_scsi.buffer_bytes", __builtin_offsetof(struct ciuki_media_cd_scsi, buffer_bytes), 40u},
    {"offsetof.ciuki_media_cd_scsi.done", __builtin_offsetof(struct ciuki_media_cd_scsi, done), 44u},
    {"offsetof.ciuki_media_cd_scsi.overrun", __builtin_offsetof(struct ciuki_media_cd_scsi, overrun), 48u},
    {"offsetof.ciuki_media_cd_scsi.status", __builtin_offsetof(struct ciuki_media_cd_scsi, status), 52u},
    {"offsetof.ciuki_media_cd_scsi.sense_bytes", __builtin_offsetof(struct ciuki_media_cd_scsi, sense_bytes), 56u},
    {"offsetof.ciuki_media_cd_scsi.sense", __builtin_offsetof(struct ciuki_media_cd_scsi, sense), 60u},
    {"offsetof.ciuki_media_cd_scsi.direction", __builtin_offsetof(struct ciuki_media_cd_scsi, direction), 78u},
    {"offsetof.ciuki_media_cd_scsi.reserved", __builtin_offsetof(struct ciuki_media_cd_scsi, reserved), 79u},
    /* fx-safedisc round 5: SPTI's TimeOutValue for an administrator's command. */
    {"offsetof.ciuki_media_cd_scsi.timeout_seconds", __builtin_offsetof(struct ciuki_media_cd_scsi, timeout_seconds), 80u},
    {"constant.CIUKI_CD_SCSI_TIMEOUT_MAX", CIUKI_CD_SCSI_TIMEOUT_MAX, 108000u},
    /* F1-43: literal copied media contract. */
    {"constant.CIUKI_MEDIA_VERSION", CIUKI_MEDIA_VERSION, 2u},
    {"constant.CIUKI_MEDIA_VERSION_1", CIUKI_MEDIA_VERSION_1, 1u},
    {"constant.CIUKI_MEDIA_NONE", CIUKI_MEDIA_NONE, 0u},
    {"constant.CIUKI_MEDIA_USB", CIUKI_MEDIA_USB, 1u},
    {"constant.CIUKI_MEDIA_OPTICAL", CIUKI_MEDIA_OPTICAL, 2u},
    {"constant.MEDIA_GET_FILESYSTEM", MEDIA_GET_FILESYSTEM, 19750u},
    {"sizeof.ciuki_media_filesystem", sizeof(struct ciuki_media_filesystem), 32u},
    {"alignof.ciuki_media_filesystem", _Alignof(struct ciuki_media_filesystem), 4u},
    {"offsetof.ciuki_media_filesystem.version", __builtin_offsetof(struct ciuki_media_filesystem, version), 0u},
    {"offsetof.ciuki_media_filesystem.size", __builtin_offsetof(struct ciuki_media_filesystem, size), 4u},
    {"offsetof.ciuki_media_filesystem.drive", __builtin_offsetof(struct ciuki_media_filesystem, drive), 8u},
    {"offsetof.ciuki_media_filesystem.generation", __builtin_offsetof(struct ciuki_media_filesystem, generation), 12u},
    {"offsetof.ciuki_media_filesystem.name", __builtin_offsetof(struct ciuki_media_filesystem, name), 16u},
    {"constant.MEDIA_GET_VOLUME", MEDIA_GET_VOLUME, 19715u},
    {"constant.CIUKI_MEDIA_REMOVABLE", CIUKI_MEDIA_REMOVABLE, 1u},
    {"constant.CIUKI_MEDIA_VOLUME_V1_SIZE", CIUKI_MEDIA_VOLUME_V1_SIZE, 96u},
    {"constant.CIUKI_MEDIA_LABEL_TEXT", CIUKI_MEDIA_LABEL_TEXT, 128u},
    {"sizeof.ciuki_media_volume", sizeof(struct ciuki_media_volume), 224u},
    {"alignof.ciuki_media_volume", _Alignof(struct ciuki_media_volume), 4u},
    {"offsetof.ciuki_media_volume.version", __builtin_offsetof(struct ciuki_media_volume, version), 0u},
    {"offsetof.ciuki_media_volume.size", __builtin_offsetof(struct ciuki_media_volume, size), 4u},
    {"offsetof.ciuki_media_volume.drive", __builtin_offsetof(struct ciuki_media_volume, drive), 8u},
    {"offsetof.ciuki_media_volume.flags", __builtin_offsetof(struct ciuki_media_volume, flags), 12u},
    {"offsetof.ciuki_media_volume.generation", __builtin_offsetof(struct ciuki_media_volume, generation), 16u},
    {"offsetof.ciuki_media_volume.id", __builtin_offsetof(struct ciuki_media_volume, id), 20u},
    {"offsetof.ciuki_media_volume.label", __builtin_offsetof(struct ciuki_media_volume, label), 60u},
    {"offsetof.ciuki_media_volume.reserved", __builtin_offsetof(struct ciuki_media_volume, reserved), 93u},
    {"offsetof.ciuki_media_volume.long_label", __builtin_offsetof(struct ciuki_media_volume, long_label), 96u},
    /* fx-17b: floppy media type, Retry load and volume space. */
    {"constant.CIUKI_MEDIA_FLOPPY", CIUKI_MEDIA_FLOPPY, 4u},
    {"constant.MEDIA_FLOPPY_LOAD", MEDIA_FLOPPY_LOAD, 19717u},
    {"constant.MEDIA_GET_SPACE", MEDIA_GET_SPACE, 19718u},
    {"constant.CIUKI_MEDIA_SPACE_COUNTING", CIUKI_MEDIA_SPACE_COUNTING, 1u},
    {"sizeof.ciuki_media_space", sizeof(struct ciuki_media_space), 32u},
    {"alignof.ciuki_media_space", _Alignof(struct ciuki_media_space), 4u},
    {"offsetof.ciuki_media_space.version", __builtin_offsetof(struct ciuki_media_space, version), 0u},
    {"offsetof.ciuki_media_space.size", __builtin_offsetof(struct ciuki_media_space, size), 4u},
    {"offsetof.ciuki_media_space.drive", __builtin_offsetof(struct ciuki_media_space, drive), 8u},
    {"offsetof.ciuki_media_space.flags", __builtin_offsetof(struct ciuki_media_space, flags), 12u},
    {"offsetof.ciuki_media_space.cluster_bytes", __builtin_offsetof(struct ciuki_media_space, cluster_bytes), 16u},
    {"offsetof.ciuki_media_space.total_clusters", __builtin_offsetof(struct ciuki_media_space, total_clusters), 20u},
    {"offsetof.ciuki_media_space.free_clusters", __builtin_offsetof(struct ciuki_media_space, free_clusters), 24u},
    {"offsetof.ciuki_media_space.reserved", __builtin_offsetof(struct ciuki_media_space, reserved), 28u},
    /* f9-02 raw disk nodes and the destination lease (0x4401..0x440F). */
    {"constant.CIUKI_DISK_CACHE_DISABLED", CIUKI_DISK_CACHE_DISABLED, 1u},
    {"constant.CIUKI_DISK_CACHE_ENABLED", CIUKI_DISK_CACHE_ENABLED, 2u},
    {"constant.CIUKI_DISK_CACHE_UNKNOWN", CIUKI_DISK_CACHE_UNKNOWN, 0u},
    {"constant.CIUKI_DISK_FLUSH_CACHE", CIUKI_DISK_FLUSH_CACHE, 4u},
    {"constant.CIUKI_DISK_FS_FAT12", CIUKI_DISK_FS_FAT12, 12u},
    {"constant.CIUKI_DISK_FS_FAT16", CIUKI_DISK_FS_FAT16, 16u},
    {"constant.CIUKI_DISK_FS_FAT32", CIUKI_DISK_FS_FAT32, 32u},
    {"constant.CIUKI_DISK_FS_NTFS", CIUKI_DISK_FS_NTFS, 7u},
    {"constant.CIUKI_DISK_IO_MAX", CIUKI_DISK_IO_MAX, 65536u},
    {"constant.CIUKI_DISK_LBA28", CIUKI_DISK_LBA28, 268435456u},
    {"constant.CIUKI_DISK_LBA48", CIUKI_DISK_LBA48, 2u},
    {"constant.CIUKI_DISK_LEASED", CIUKI_DISK_LEASED, 8u},
    {"constant.CIUKI_DISK_LEASE_HELD", CIUKI_DISK_LEASE_HELD, 1u},
    {"constant.CIUKI_DISK_LEASE_NONE", CIUKI_DISK_LEASE_NONE, 0u},
    {"constant.CIUKI_DISK_LEASE_PUBLISHED", CIUKI_DISK_LEASE_PUBLISHED, 2u},
    {"constant.CIUKI_DISK_LEASE_RELEASED", CIUKI_DISK_LEASE_RELEASED, 3u},
    {"constant.CIUKI_DISK_LEASE_REVOKED", CIUKI_DISK_LEASE_REVOKED, 4u},
    {"constant.CIUKI_DISK_PRESENT", CIUKI_DISK_PRESENT, 1u},
    {"constant.CIUKI_DISK_PUBLISHED", CIUKI_DISK_PUBLISHED, 16u},
    {"constant.CIUKI_DISK_RECHECK_SEAL", CIUKI_DISK_RECHECK_SEAL, 1u},
    {"constant.CIUKI_DISK_SECTOR", CIUKI_DISK_SECTOR, 512u},
    {"constant.DISK_GET_PATH", DISK_GET_PATH, 0x440eu},
    {"sizeof.ciuki_disk_path", sizeof(struct ciuki_disk_path), 40u},
    {"alignof.ciuki_disk_path", _Alignof(struct ciuki_disk_path), 4u},
    {"offsetof.ciuki_disk_path.version", __builtin_offsetof(struct ciuki_disk_path,version), 0u},
    {"offsetof.ciuki_disk_path.size", __builtin_offsetof(struct ciuki_disk_path,size), 4u},
    {"offsetof.ciuki_disk_path.controller", __builtin_offsetof(struct ciuki_disk_path,controller), 8u},
    {"offsetof.ciuki_disk_path.hardware", __builtin_offsetof(struct ciuki_disk_path,hardware), 12u},
    {"offsetof.ciuki_disk_path.channel", __builtin_offsetof(struct ciuki_disk_path,channel), 16u},
    {"offsetof.ciuki_disk_path.unit", __builtin_offsetof(struct ciuki_disk_path,unit), 20u},
    {"offsetof.ciuki_disk_path.taskfile", __builtin_offsetof(struct ciuki_disk_path,taskfile), 24u},
    {"offsetof.ciuki_disk_path.control", __builtin_offsetof(struct ciuki_disk_path,control), 28u},
    {"offsetof.ciuki_disk_path.generation", __builtin_offsetof(struct ciuki_disk_path,generation), 32u},
    {"offsetof.ciuki_disk_path.install_refused", __builtin_offsetof(struct ciuki_disk_path,install_refused), 36u},
    {"constant.CIUKI_DISK_SLOTS", CIUKI_DISK_SLOTS, 16u},
    {"constant.CIUKI_DISK_VERSION", CIUKI_DISK_VERSION, 1u},
    {"constant.CIUKI_DISK_VOLUMES_MAX", CIUKI_DISK_VOLUMES_MAX, 8u},
    {"constant.CIUKI_DISK_VOLUME_READONLY", CIUKI_DISK_VOLUME_READONLY, 1u},
    {"constant.CIUKI_FAT_RO_ACTIVE_ONLY", CIUKI_FAT_RO_ACTIVE_ONLY, 256u},
    {"constant.CIUKI_FAT_RO_COPIES", CIUKI_FAT_RO_COPIES, 16u},
    {"constant.CIUKI_FAT_RO_CORRUPT", CIUKI_FAT_RO_CORRUPT, 32u},
    {"constant.CIUKI_FAT_RO_DIRTY", CIUKI_FAT_RO_DIRTY, 4u},
    {"constant.CIUKI_FAT_RO_DURABILITY", CIUKI_FAT_RO_DURABILITY, 2u},
    {"constant.CIUKI_FAT_RO_IO_FLAG", CIUKI_FAT_RO_IO_FLAG, 8u},
    {"constant.CIUKI_FAT_RO_LOST", CIUKI_FAT_RO_LOST, 64u},
    {"constant.CIUKI_FAT_RO_REQUEST", CIUKI_FAT_RO_REQUEST, 1u},
    {"constant.CIUKI_FAT_RO_WRITE_ERROR", CIUKI_FAT_RO_WRITE_ERROR, 128u},
    {"constant.DISK_FLUSH", DISK_FLUSH, 17412u},
    {"constant.DISK_GET_INFO", DISK_GET_INFO, 17409u},
    {"constant.DISK_LEASE_ACQUIRE", DISK_LEASE_ACQUIRE, 17410u},
    {"constant.DISK_LEASE_RELEASE", DISK_LEASE_RELEASE, 17411u},
    {"constant.DISK_LEASE_STATE", DISK_LEASE_STATE, 17414u},
    {"constant.DISK_PUBLISH", DISK_PUBLISH, 17413u},
    {"constant.DISK_RECHECK", DISK_RECHECK, 17416u},
    {"constant.DISK_SET_PHASE", DISK_SET_PHASE, 17415u},
    {"sizeof.ciuki_disk_format", sizeof(struct ciuki_disk_format), 36u},
    {"alignof.ciuki_disk_format", _Alignof(struct ciuki_disk_format), 4u},
    {"offsetof.ciuki_disk_format.version", __builtin_offsetof(struct ciuki_disk_format, version), 0u},
    {"offsetof.ciuki_disk_format.size", __builtin_offsetof(struct ciuki_disk_format, size), 4u},
    {"offsetof.ciuki_disk_format.start", __builtin_offsetof(struct ciuki_disk_format, start), 8u},
    {"offsetof.ciuki_disk_format.sectors", __builtin_offsetof(struct ciuki_disk_format, sectors), 12u},
    {"offsetof.ciuki_disk_format.flags", __builtin_offsetof(struct ciuki_disk_format, flags), 16u},
    {"offsetof.ciuki_disk_format.filesystem", __builtin_offsetof(struct ciuki_disk_format, filesystem), 20u},
    {"offsetof.ciuki_disk_format.label", __builtin_offsetof(struct ciuki_disk_format, label), 24u},
    {"constant.CIUKI_SYS_BLOCK_JOB", CIUKI_SYS_BLOCK_JOB, 108u},
    {"constant.CIUKI_BLOCK_JOB_VERSION", CIUKI_BLOCK_JOB_VERSION, 1u},
    {"constant.CIUKI_BLOCK_JOB_START", CIUKI_BLOCK_JOB_START, 0u},
    {"constant.CIUKI_BLOCK_JOB_READ", CIUKI_BLOCK_JOB_READ, 1u},
    {"constant.CIUKI_BLOCK_JOB_WRITE", CIUKI_BLOCK_JOB_WRITE, 2u},
    {"constant.CIUKI_BLOCK_JOB_SYNC", CIUKI_BLOCK_JOB_SYNC, 3u},
    {"constant.CIUKI_BLOCK_JOB_PROGRESS", CIUKI_BLOCK_JOB_PROGRESS, 4u},
    {"constant.CIUKI_BLOCK_JOB_DONE", CIUKI_BLOCK_JOB_DONE, 5u},
    {"constant.CIUKI_BLOCK_JOB_QUERY", CIUKI_BLOCK_JOB_QUERY, 0u},
    {"constant.CIUKI_BLOCK_JOB_APPLY", CIUKI_BLOCK_JOB_APPLY, 1u},
    {"constant.CIUKI_BLOCK_JOB_SECTORS", CIUKI_BLOCK_JOB_SECTORS, 128u},
    {"sizeof.ciuki_block_job", sizeof(struct ciuki_block_job), 216u},
    {"alignof.ciuki_block_job", _Alignof(struct ciuki_block_job), 4u},
    {"offsetof.ciuki_block_job.version", __builtin_offsetof(struct ciuki_block_job, version), 0u},
    {"offsetof.ciuki_block_job.size", __builtin_offsetof(struct ciuki_block_job, size), 4u},
    {"offsetof.ciuki_block_job.operation", __builtin_offsetof(struct ciuki_block_job, operation), 8u},
    {"offsetof.ciuki_block_job.mode", __builtin_offsetof(struct ciuki_block_job, mode), 12u},
    {"offsetof.ciuki_block_job.disk_sectors", __builtin_offsetof(struct ciuki_block_job, disk_sectors), 16u},
    {"offsetof.ciuki_block_job.old_start", __builtin_offsetof(struct ciuki_block_job, old_start), 24u},
    {"offsetof.ciuki_block_job.old_count", __builtin_offsetof(struct ciuki_block_job, old_count), 32u},
    {"offsetof.ciuki_block_job.new_start", __builtin_offsetof(struct ciuki_block_job, new_start), 40u},
    {"offsetof.ciuki_block_job.new_count", __builtin_offsetof(struct ciuki_block_job, new_count), 48u},
    {"offsetof.ciuki_block_job.min_sectors", __builtin_offsetof(struct ciuki_block_job, min_sectors), 56u},
    {"offsetof.ciuki_block_job.used_sectors", __builtin_offsetof(struct ciuki_block_job, used_sectors), 64u},
    {"offsetof.ciuki_block_job.sector", __builtin_offsetof(struct ciuki_block_job, sector), 72u},
    {"offsetof.ciuki_block_job.count", __builtin_offsetof(struct ciuki_block_job, count), 80u},
    {"offsetof.ciuki_block_job.buffer", __builtin_offsetof(struct ciuki_block_job, buffer), 84u},
    {"offsetof.ciuki_block_job.percent", __builtin_offsetof(struct ciuki_block_job, percent), 88u},
    {"offsetof.ciuki_block_job.peak_kib", __builtin_offsetof(struct ciuki_block_job, peak_kib), 92u},
    {"offsetof.ciuki_block_job.result", __builtin_offsetof(struct ciuki_block_job, result), 96u},
    {"offsetof.ciuki_block_job.phase", __builtin_offsetof(struct ciuki_block_job, phase), 100u},
    {"offsetof.ciuki_block_job.reason", __builtin_offsetof(struct ciuki_block_job, reason), 116u},
    {"offsetof.ciuki_block_job.reserved", __builtin_offsetof(struct ciuki_block_job, reserved), 212u},
    {"sizeof.ciuki_disk_resize", sizeof(struct ciuki_disk_resize), 128u},
    {"alignof.ciuki_disk_resize", _Alignof(struct ciuki_disk_resize), 4u},
    {"offsetof.ciuki_disk_resize.version", __builtin_offsetof(struct ciuki_disk_resize, version), 0u},
    {"offsetof.ciuki_disk_resize.size", __builtin_offsetof(struct ciuki_disk_resize, size), 4u},
    {"offsetof.ciuki_disk_resize.action", __builtin_offsetof(struct ciuki_disk_resize, action), 8u},
    {"offsetof.ciuki_disk_resize.start", __builtin_offsetof(struct ciuki_disk_resize, start), 12u},
    {"offsetof.ciuki_disk_resize.sectors", __builtin_offsetof(struct ciuki_disk_resize, sectors), 16u},
    {"offsetof.ciuki_disk_resize.new_start", __builtin_offsetof(struct ciuki_disk_resize, new_start), 20u},
    {"offsetof.ciuki_disk_resize.new_sectors", __builtin_offsetof(struct ciuki_disk_resize, new_sectors), 24u},
    {"offsetof.ciuki_disk_resize.flags", __builtin_offsetof(struct ciuki_disk_resize, flags), 28u},
    {"offsetof.ciuki_disk_resize.min_sectors", __builtin_offsetof(struct ciuki_disk_resize, min_sectors), 32u},
    {"offsetof.ciuki_disk_resize.max_sectors", __builtin_offsetof(struct ciuki_disk_resize, max_sectors), 36u},
    {"offsetof.ciuki_disk_resize.cluster_bytes", __builtin_offsetof(struct ciuki_disk_resize, cluster_bytes), 40u},
    {"offsetof.ciuki_disk_resize.fat_type", __builtin_offsetof(struct ciuki_disk_resize, fat_type), 44u},
    {"offsetof.ciuki_disk_resize.state", __builtin_offsetof(struct ciuki_disk_resize, state), 48u},
    {"offsetof.ciuki_disk_resize.percent", __builtin_offsetof(struct ciuki_disk_resize, percent), 52u},
    {"offsetof.ciuki_disk_resize.result", __builtin_offsetof(struct ciuki_disk_resize, result), 56u},
    {"offsetof.ciuki_disk_resize.drive", __builtin_offsetof(struct ciuki_disk_resize, drive), 60u},
    {"offsetof.ciuki_disk_resize.reason", __builtin_offsetof(struct ciuki_disk_resize, reason), 64u},
    {"sizeof.ciuki_disk_rescan", sizeof(struct ciuki_disk_rescan), 20u},
    {"alignof.ciuki_disk_rescan", _Alignof(struct ciuki_disk_rescan), 4u},
    {"offsetof.ciuki_disk_rescan.version", __builtin_offsetof(struct ciuki_disk_rescan, version), 0u},
    {"offsetof.ciuki_disk_rescan.size", __builtin_offsetof(struct ciuki_disk_rescan, size), 4u},
    {"offsetof.ciuki_disk_rescan.start", __builtin_offsetof(struct ciuki_disk_rescan, start), 8u},
    {"offsetof.ciuki_disk_rescan.sectors", __builtin_offsetof(struct ciuki_disk_rescan, sectors), 12u},
    {"offsetof.ciuki_disk_rescan.drive", __builtin_offsetof(struct ciuki_disk_rescan, drive), 16u},
    {"alignof.ciuki_disk_info", _Alignof(struct ciuki_disk_info), 4u},
    {"offsetof.ciuki_disk_info.lba_limit", __builtin_offsetof(struct ciuki_disk_info, lba_limit), 32u},
    {"offsetof.ciuki_disk_info.version", __builtin_offsetof(struct ciuki_disk_info, version), 0u},
    {"offsetof.ciuki_disk_info.size", __builtin_offsetof(struct ciuki_disk_info, size), 4u},
    {"offsetof.ciuki_disk_info.disk", __builtin_offsetof(struct ciuki_disk_info, disk), 8u},
    {"offsetof.ciuki_disk_info.flags", __builtin_offsetof(struct ciuki_disk_info, flags), 12u},
    {"offsetof.ciuki_disk_info.sector_size", __builtin_offsetof(struct ciuki_disk_info, sector_size), 24u},
    {"offsetof.ciuki_disk_info.write_cache", __builtin_offsetof(struct ciuki_disk_info, write_cache), 28u},
    {"offsetof.ciuki_disk_info.model", __builtin_offsetof(struct ciuki_disk_info, model), 40u},
    {"offsetof.ciuki_disk_info.serial", __builtin_offsetof(struct ciuki_disk_info, serial), 81u},
    {"offsetof.ciuki_disk_info.firmware", __builtin_offsetof(struct ciuki_disk_info, firmware), 102u},
    {"offsetof.ciuki_disk_info.volume_count", __builtin_offsetof(struct ciuki_disk_info, volume_count), 112u},
    {"offsetof.ciuki_disk_info.reserved1", __builtin_offsetof(struct ciuki_disk_info, reserved1), 116u},
    {"offsetof.ciuki_disk_request.version", __builtin_offsetof(struct ciuki_disk_request, version), 0u},
    {"offsetof.ciuki_disk_request.size", __builtin_offsetof(struct ciuki_disk_request, size), 4u},
    {"offsetof.ciuki_disk_request.flags", __builtin_offsetof(struct ciuki_disk_request, flags), 8u},
    {"offsetof.ciuki_disk_request.reserved", __builtin_offsetof(struct ciuki_disk_request, reserved), 12u},
    {"offsetof.ciuki_disk_lease.version", __builtin_offsetof(struct ciuki_disk_lease, version), 0u},
    {"offsetof.ciuki_disk_lease.size", __builtin_offsetof(struct ciuki_disk_lease, size), 4u},
    {"offsetof.ciuki_disk_lease.disk", __builtin_offsetof(struct ciuki_disk_lease, disk), 8u},
    {"offsetof.ciuki_disk_lease.state", __builtin_offsetof(struct ciuki_disk_lease, state), 12u},
    {"offsetof.ciuki_disk_lease.holder", __builtin_offsetof(struct ciuki_disk_lease, holder), 16u},
    {"offsetof.ciuki_disk_lease.generation", __builtin_offsetof(struct ciuki_disk_lease, generation), 20u},
    {"offsetof.ciuki_disk_lease.reads", __builtin_offsetof(struct ciuki_disk_lease, reads), 32u},
    {"offsetof.ciuki_disk_lease.writes", __builtin_offsetof(struct ciuki_disk_lease, writes), 40u},
    {"offsetof.ciuki_disk_lease.flushes", __builtin_offsetof(struct ciuki_disk_lease, flushes), 48u},
    {"offsetof.ciuki_disk_recheck.version", __builtin_offsetof(struct ciuki_disk_recheck, version), 0u},
    {"offsetof.ciuki_disk_recheck.size", __builtin_offsetof(struct ciuki_disk_recheck, size), 4u},
    {"offsetof.ciuki_disk_recheck.flags", __builtin_offsetof(struct ciuki_disk_recheck, flags), 8u},
    {"offsetof.ciuki_disk_recheck.drive", __builtin_offsetof(struct ciuki_disk_recheck, drive), 12u},
    {"offsetof.ciuki_disk_recheck.reasons", __builtin_offsetof(struct ciuki_disk_recheck, reasons), 16u},
    {"offsetof.ciuki_disk_recheck.fat_type", __builtin_offsetof(struct ciuki_disk_recheck, fat_type), 20u},
    {"offsetof.ciuki_disk_recheck.clusters", __builtin_offsetof(struct ciuki_disk_recheck, clusters), 24u},
    {"offsetof.ciuki_disk_recheck.free_clusters", __builtin_offsetof(struct ciuki_disk_recheck, free_clusters), 28u},
    {"offsetof.ciuki_disk_recheck.lost_clusters", __builtin_offsetof(struct ciuki_disk_recheck, lost_clusters), 32u},
    {"offsetof.ciuki_disk_recheck.scan_passes", __builtin_offsetof(struct ciuki_disk_recheck, scan_passes), 36u},
    {"offsetof.ciuki_disk_recheck.scan_ms", __builtin_offsetof(struct ciuki_disk_recheck, scan_ms), 40u},
    {"offsetof.ciuki_disk_recheck.lfn_orphans", __builtin_offsetof(struct ciuki_disk_recheck, lfn_orphans), 44u},
    {"offsetof.ciuki_disk_recheck.lfn_invalid", __builtin_offsetof(struct ciuki_disk_recheck, lfn_invalid), 48u},
    {"offsetof.ciuki_disk_recheck.lfn_bad_checksum", __builtin_offsetof(struct ciuki_disk_recheck, lfn_bad_checksum), 52u},
    {"offsetof.ciuki_disk_recheck.reserved", __builtin_offsetof(struct ciuki_disk_recheck, reserved), 56u},
    {"offsetof.ciuki_disk_info.reserved0", __builtin_offsetof(struct ciuki_disk_info, reserved0), 111u},
    {"offsetof.ciuki_disk_info.sectors", __builtin_offsetof(struct ciuki_disk_info, sectors), 16u},
    {"offsetof.ciuki_disk_info.volumes", __builtin_offsetof(struct ciuki_disk_info, volumes), 120u},
    {"sizeof.ciuki_disk_info", sizeof(struct ciuki_disk_info), 344u},
    {"alignof.ciuki_disk_lease", _Alignof(struct ciuki_disk_lease), 4u},
    {"offsetof.ciuki_disk_lease.drive", __builtin_offsetof(struct ciuki_disk_lease, drive), 24u},
    {"offsetof.ciuki_disk_lease.phase", __builtin_offsetof(struct ciuki_disk_lease, phase), 56u},
    {"offsetof.ciuki_disk_lease.reason", __builtin_offsetof(struct ciuki_disk_lease, reason), 88u},
    {"offsetof.ciuki_disk_lease.reasons", __builtin_offsetof(struct ciuki_disk_lease, reasons), 28u},
    {"sizeof.ciuki_disk_lease", sizeof(struct ciuki_disk_lease), 112u},
    {"alignof.ciuki_disk_recheck", _Alignof(struct ciuki_disk_recheck), 4u},
    {"sizeof.ciuki_disk_recheck", sizeof(struct ciuki_disk_recheck), 64u},
    {"alignof.ciuki_disk_request", _Alignof(struct ciuki_disk_request), 4u},
    {"sizeof.ciuki_disk_request", sizeof(struct ciuki_disk_request), 16u},
    {"alignof.ciuki_disk_volume", _Alignof(struct ciuki_disk_volume), 4u},
    {"offsetof.ciuki_disk_volume.drive", __builtin_offsetof(struct ciuki_disk_volume, drive), 0u},
    {"offsetof.ciuki_disk_volume.flags", __builtin_offsetof(struct ciuki_disk_volume, flags), 12u},
    {"offsetof.ciuki_disk_volume.fs", __builtin_offsetof(struct ciuki_disk_volume, fs), 8u},
    {"offsetof.ciuki_disk_volume.label", __builtin_offsetof(struct ciuki_disk_volume, label), 16u},
    {"offsetof.ciuki_disk_volume.partition", __builtin_offsetof(struct ciuki_disk_volume, partition), 4u},
    {"sizeof.ciuki_disk_volume", sizeof(struct ciuki_disk_volume), 28u},
    {"constant.MEDIA_GET_STATE", MEDIA_GET_STATE, 19713u},
    {"constant.MEDIA_GET_NTFS_STATUS", MEDIA_GET_NTFS_STATUS, 19746u},
    {"constant.CIUKI_MEDIA_NTFS_SLOTS", CIUKI_MEDIA_NTFS_SLOTS, 8u},
    {"sizeof.ciuki_ntfs_status", sizeof(struct ciuki_ntfs_status), 192u},
    {"constant.CIUKI_NTFS_STATUS_V1_SIZE", CIUKI_NTFS_STATUS_V1_SIZE, 152u},
    {"constant.CIUKI_NTFS_STATUS_MOUNTED", CIUKI_NTFS_STATUS_MOUNTED, 1u},
    {"constant.CIUKI_NTFS_STATUS_WRITABLE", CIUKI_NTFS_STATUS_WRITABLE, 2u},
    {"constant.CIUKI_NTFS_STATUS_REMOVABLE", CIUKI_NTFS_STATUS_REMOVABLE, 4u},
    {"constant.CIUKI_NTFS_STATUS_NOT_NTFS", CIUKI_NTFS_STATUS_NOT_NTFS, 8u},
    {"alignof.ciuki_ntfs_status", _Alignof(struct ciuki_ntfs_status), 4u},
    {"offsetof.ciuki_ntfs_status.version", __builtin_offsetof(struct ciuki_ntfs_status, version), 0u},
    {"offsetof.ciuki_ntfs_status.size", __builtin_offsetof(struct ciuki_ntfs_status, size), 4u},
    {"offsetof.ciuki_ntfs_status.slot", __builtin_offsetof(struct ciuki_ntfs_status, slot), 8u},
    {"offsetof.ciuki_ntfs_status.disk", __builtin_offsetof(struct ciuki_ntfs_status, disk), 12u},
    {"offsetof.ciuki_ntfs_status.partition", __builtin_offsetof(struct ciuki_ntfs_status, partition), 16u},
    {"offsetof.ciuki_ntfs_status.error", __builtin_offsetof(struct ciuki_ntfs_status, error), 20u},
    {"offsetof.ciuki_ntfs_status.reason", __builtin_offsetof(struct ciuki_ntfs_status, reason), 24u},
    {"offsetof.ciuki_ntfs_status.drive", __builtin_offsetof(struct ciuki_ntfs_status, drive), 152u},
    {"offsetof.ciuki_ntfs_status.flags", __builtin_offsetof(struct ciuki_ntfs_status, flags), 156u},
    {"offsetof.ciuki_ntfs_status.code", __builtin_offsetof(struct ciuki_ntfs_status, code), 160u},
    {"constant.MEDIA_SAFE_REMOVE", MEDIA_SAFE_REMOVE, 19714u},
    {"constant.MEDIA_IMAGE_MOUNT", MEDIA_IMAGE_MOUNT, 19751u},
    {"constant.MEDIA_IMAGE_LIST", MEDIA_IMAGE_LIST, 19752u},
    {"constant.CIUKI_MEDIA_IMAGE_VERSION", CIUKI_MEDIA_IMAGE_VERSION, 1u},
    {"constant.CIUKI_MEDIA_IMAGE_PATH", CIUKI_MEDIA_IMAGE_PATH, 1024u},
    {"sizeof.ciuki_media_image", sizeof(struct ciuki_media_image), 1080u},
    {"alignof.ciuki_media_image", _Alignof(struct ciuki_media_image), 4u},
    {"offsetof.ciuki_media_image.version", __builtin_offsetof(struct ciuki_media_image, version), 0u},
    {"offsetof.ciuki_media_image.size", __builtin_offsetof(struct ciuki_media_image, size), 4u},
    {"offsetof.ciuki_media_image.drive", __builtin_offsetof(struct ciuki_media_image, drive), 8u},
    {"offsetof.ciuki_media_image.generation", __builtin_offsetof(struct ciuki_media_image, generation), 12u},
    {"offsetof.ciuki_media_image.sectors", __builtin_offsetof(struct ciuki_media_image, sectors), 16u},
    {"offsetof.ciuki_media_image.label", __builtin_offsetof(struct ciuki_media_image, label), 20u},
    {"offsetof.ciuki_media_image.path", __builtin_offsetof(struct ciuki_media_image, path), 56u},
    {"sizeof.ciuki_media_state_v1", sizeof(struct ciuki_media_state_v1), 120u},
    {"alignof.ciuki_media_state_v1", _Alignof(struct ciuki_media_state_v1), 4u},
    {"offsetof.ciuki_media_state_v1.version", __builtin_offsetof(struct ciuki_media_state_v1, version), 0u},
    {"offsetof.ciuki_media_state_v1.size", __builtin_offsetof(struct ciuki_media_state_v1, size), 4u},
    {"offsetof.ciuki_media_state_v1.removable_mask", __builtin_offsetof(struct ciuki_media_state_v1, removable_mask), 8u},
    {"offsetof.ciuki_media_state_v1.reserved", __builtin_offsetof(struct ciuki_media_state_v1, reserved), 12u},
    {"offsetof.ciuki_media_state_v1.generation", __builtin_offsetof(struct ciuki_media_state_v1, generation), 16u},
    {"sizeof.ciuki_media_state", sizeof(struct ciuki_media_state), 224u},
    {"alignof.ciuki_media_state", _Alignof(struct ciuki_media_state), 4u},
    {"offsetof.ciuki_media_state.version", __builtin_offsetof(struct ciuki_media_state, version), 0u},
    {"offsetof.ciuki_media_state.size", __builtin_offsetof(struct ciuki_media_state, size), 4u},
    {"offsetof.ciuki_media_state.removable_mask", __builtin_offsetof(struct ciuki_media_state, removable_mask), 8u},
    {"offsetof.ciuki_media_state.usb_unrecognized", __builtin_offsetof(struct ciuki_media_state, usb_unrecognized), 12u},
    {"offsetof.ciuki_media_state.generation", __builtin_offsetof(struct ciuki_media_state, generation), 16u},
    {"offsetof.ciuki_media_state.type", __builtin_offsetof(struct ciuki_media_state, type), 120u},
    {"sizeof.ciuki_media_remove", sizeof(struct ciuki_media_remove), 16u},
    {"alignof.ciuki_media_remove", _Alignof(struct ciuki_media_remove), 4u},
    {"offsetof.ciuki_media_remove.version", __builtin_offsetof(struct ciuki_media_remove, version), 0u},
    {"offsetof.ciuki_media_remove.size", __builtin_offsetof(struct ciuki_media_remove, size), 4u},
    {"offsetof.ciuki_media_remove.drive", __builtin_offsetof(struct ciuki_media_remove, drive), 8u},
    {"offsetof.ciuki_media_remove.generation", __builtin_offsetof(struct ciuki_media_remove, generation), 12u},
    {"constant.MEDIA_GET_BLOCKERS", MEDIA_GET_BLOCKERS, 0x4d04u},
    {"constant.CIUKI_MEDIA_SAFE_REMOVED", CIUKI_MEDIA_SAFE_REMOVED, 3u},
    {"constant.CIUKI_MEDIA_USB_QUARANTINED", CIUKI_MEDIA_USB_QUARANTINED, 4u},
    {"sizeof.ciuki_media_program", sizeof(struct ciuki_media_program), 36u},
    {"alignof.ciuki_media_program", _Alignof(struct ciuki_media_program), 4u},
    {"offsetof.ciuki_media_program.pid", __builtin_offsetof(struct ciuki_media_program, pid), 0u},
    {"offsetof.ciuki_media_program.name", __builtin_offsetof(struct ciuki_media_program, name), 4u},
    {"sizeof.ciuki_media_blockers", sizeof(struct ciuki_media_blockers), 2324u},
    {"alignof.ciuki_media_blockers", _Alignof(struct ciuki_media_blockers), 4u},
    {"offsetof.ciuki_media_blockers.version", __builtin_offsetof(struct ciuki_media_blockers, version), 0u},
    {"offsetof.ciuki_media_blockers.size", __builtin_offsetof(struct ciuki_media_blockers, size), 4u},
    {"offsetof.ciuki_media_blockers.drive", __builtin_offsetof(struct ciuki_media_blockers, drive), 8u},
    {"offsetof.ciuki_media_blockers.generation", __builtin_offsetof(struct ciuki_media_blockers, generation), 12u},
    {"offsetof.ciuki_media_blockers.count", __builtin_offsetof(struct ciuki_media_blockers, count), 16u},
    {"offsetof.ciuki_media_blockers.programs", __builtin_offsetof(struct ciuki_media_blockers, programs), 20u},
    /* Network tray: independent literal wire contract, including padding. */
    {"constant.CIUKI_NET_VERSION", CIUKI_NET_VERSION, 1u},
    {"constant.NET_GET_STATE", NET_GET_STATE, 0x4301u},
    {"constant.CIUKI_NET_LINK_UNKNOWN", CIUKI_NET_LINK_UNKNOWN, 0u},
    {"constant.CIUKI_NET_LINK_DOWN", CIUKI_NET_LINK_DOWN, 1u},
    {"constant.CIUKI_NET_LINK_UP", CIUKI_NET_LINK_UP, 2u},
    {"constant.CIUKI_NET_STOPPED", CIUKI_NET_STOPPED, 0u},
    {"constant.CIUKI_NET_RUNNING", CIUKI_NET_RUNNING, 1u},
    {"constant.CIUKI_NET_QUARANTINED", CIUKI_NET_QUARANTINED, 2u},
    {"sizeof.ciuki_net_state", sizeof(struct ciuki_net_state), 96u},
    {"alignof.ciuki_net_state", _Alignof(struct ciuki_net_state), 4u},
    {"offsetof.ciuki_net_state.version", __builtin_offsetof(struct ciuki_net_state, version), 0u},
    {"offsetof.ciuki_net_state.size", __builtin_offsetof(struct ciuki_net_state, size), 4u},
    {"offsetof.ciuki_net_state.present", __builtin_offsetof(struct ciuki_net_state, present), 8u},
    {"offsetof.ciuki_net_state.driver", __builtin_offsetof(struct ciuki_net_state, driver), 12u},
    {"offsetof.ciuki_net_state.mac", __builtin_offsetof(struct ciuki_net_state, mac), 28u},
    {"offsetof.ciuki_net_state.reserved0", __builtin_offsetof(struct ciuki_net_state, reserved0), 34u},
    {"offsetof.ciuki_net_state.link", __builtin_offsetof(struct ciuki_net_state, link), 36u},
    {"offsetof.ciuki_net_state.state", __builtin_offsetof(struct ciuki_net_state, state), 40u},
    {"offsetof.ciuki_net_state.reason", __builtin_offsetof(struct ciuki_net_state, reason), 44u},
    {"offsetof.ciuki_net_state.reserved1", __builtin_offsetof(struct ciuki_net_state, reserved1), 68u},
    {"offsetof.ciuki_net_state.rx_frames", __builtin_offsetof(struct ciuki_net_state, rx_frames), 72u},
    {"offsetof.ciuki_net_state.tx_frames", __builtin_offsetof(struct ciuki_net_state, tx_frames), 80u},
    {"offsetof.ciuki_net_state.address_configured", __builtin_offsetof(struct ciuki_net_state, address_configured), 88u},
    {"offsetof.ciuki_net_state.ipv4", __builtin_offsetof(struct ciuki_net_state, ipv4), 92u},
    /* f2-100: netctl (syscall 90) records and constants. */
    {"constant.CIUKI_DUN_VERSION", CIUKI_DUN_VERSION, 1u},
    {"constant.CIUKI_DUN_GET", CIUKI_DUN_GET, 16u},
    {"constant.CIUKI_DUN_CONNECT", CIUKI_DUN_CONNECT, 17u},
    {"constant.CIUKI_DUN_DISCONNECT", CIUKI_DUN_DISCONNECT, 18u},
    {"constant.CIUKI_DUN_OFFLINE", CIUKI_DUN_OFFLINE, 0u},
    {"constant.CIUKI_DUN_DIALING", CIUKI_DUN_DIALING, 1u},
    {"constant.CIUKI_DUN_NEGOTIATING", CIUKI_DUN_NEGOTIATING, 2u},
    {"constant.CIUKI_DUN_CONNECTED", CIUKI_DUN_CONNECTED, 3u},
    {"constant.CIUKI_DUN_FAILED", CIUKI_DUN_FAILED, 4u},
    {"constant.CIUKI_DUN_ENCRYPTED_PASSWORD", CIUKI_DUN_ENCRYPTED_PASSWORD, 1u},
    {"constant.CIUKI_DUN_ENCRYPT_DATA", CIUKI_DUN_ENCRYPT_DATA, 2u},
    {"constant.CIUKI_DUN_DEFAULT_ROUTE", CIUKI_DUN_DEFAULT_ROUTE, 4u},
    {"constant.CIUKI_DUN_DIRECT", CIUKI_DUN_DIRECT, 8u},
    {"constant.CIUKI_DUN_VPN", CIUKI_DUN_VPN, 16u},
    {"constant.CIUKI_DUN_CABLE_GUEST", CIUKI_DUN_CABLE_GUEST, 32u},
    {"constant.CIUKI_DUN_CABLE_HOST", CIUKI_DUN_CABLE_HOST, 64u},
    {"constant.CIUKI_DUN_ANSWER", CIUKI_DUN_ANSWER, 128u},
    {"constant.CIUKI_DUN_COMPRESS", CIUKI_DUN_COMPRESS, 512u},
    {"constant.CIUKI_DUN_CALLER", CIUKI_DUN_CALLER, 256u},
    {"sizeof.ciuki_dialup", sizeof(struct ciuki_dialup), 380u},
    {"alignof.ciuki_dialup", _Alignof(struct ciuki_dialup), 4u},
    {"offsetof.ciuki_dialup.version", __builtin_offsetof(struct ciuki_dialup, version), 0u},
    {"offsetof.ciuki_dialup.size", __builtin_offsetof(struct ciuki_dialup, size), 4u},
    {"offsetof.ciuki_dialup.generation", __builtin_offsetof(struct ciuki_dialup, generation), 8u},
    {"offsetof.ciuki_dialup.state", __builtin_offsetof(struct ciuki_dialup, state), 12u},
    {"offsetof.ciuki_dialup.port", __builtin_offsetof(struct ciuki_dialup, port), 16u},
    {"offsetof.ciuki_dialup.baud", __builtin_offsetof(struct ciuki_dialup, baud), 20u},
    {"offsetof.ciuki_dialup.flags", __builtin_offsetof(struct ciuki_dialup, flags), 24u},
    {"offsetof.ciuki_dialup.idle_seconds", __builtin_offsetof(struct ciuki_dialup, idle_seconds), 28u},
    {"offsetof.ciuki_dialup.address", __builtin_offsetof(struct ciuki_dialup, address), 32u},
    {"offsetof.ciuki_dialup.peer", __builtin_offsetof(struct ciuki_dialup, peer), 36u},
    {"offsetof.ciuki_dialup.dns", __builtin_offsetof(struct ciuki_dialup, dns), 40u},
    {"offsetof.ciuki_dialup.error", __builtin_offsetof(struct ciuki_dialup, error), 48u},
    {"offsetof.ciuki_dialup.received", __builtin_offsetof(struct ciuki_dialup, received), 52u},
    {"offsetof.ciuki_dialup.transmitted", __builtin_offsetof(struct ciuki_dialup, transmitted), 56u},
    {"offsetof.ciuki_dialup.phone", __builtin_offsetof(struct ciuki_dialup, phone), 60u},
    {"offsetof.ciuki_dialup.user", __builtin_offsetof(struct ciuki_dialup, user), 124u},
    {"offsetof.ciuki_dialup.password", __builtin_offsetof(struct ciuki_dialup, password), 252u},
    {"constant.NET_PROVIDER_CONTROL", NET_PROVIDER_CONTROL, 17155u},
    {"constant.CIUKI_NETWORK_VERSION", CIUKI_NETWORK_VERSION, 1u},
    {"constant.CIUKI_NETWORK_MAP", CIUKI_NETWORK_MAP, 1u},
    {"constant.CIUKI_NETWORK_DISCONNECT", CIUKI_NETWORK_DISCONNECT, 2u},
    {"constant.CIUKI_NETWORK_QUERY", CIUKI_NETWORK_QUERY, 3u},
    {"constant.CIUKI_NETWORK_RECONNECT", CIUKI_NETWORK_RECONNECT, 4u},
    {"constant.CIUKI_NETWORK_ENUM", CIUKI_NETWORK_ENUM, 5u},
    {"constant.CIUKI_NETWORK_REMEMBER", CIUKI_NETWORK_REMEMBER, 1u},
    {"constant.CIUKI_NETWORK_FORCE", CIUKI_NETWORK_FORCE, 4u},
    {"constant.CIUKI_NETWORK_SAVE_PASSWORD", CIUKI_NETWORK_SAVE_PASSWORD, 16u},
    {"constant.CIUKI_NETWORK_CACHE_SET", CIUKI_NETWORK_CACHE_SET, 9u},
    {"constant.CIUKI_NETWORK_CACHE_GET", CIUKI_NETWORK_CACHE_GET, 10u},
    {"constant.CIUKI_NETWORK_CACHE_REMOVE", CIUKI_NETWORK_CACHE_REMOVE, 11u},
    {"constant.CIUKI_NETWORK_CACHE_ENUM", CIUKI_NETWORK_CACHE_ENUM, 12u},
    {"constant.CIUKI_NETWORK_CACHE_SESSION", CIUKI_NETWORK_CACHE_SESSION, 32u},
    {"constant.CIUKI_NETWORK_DOMAIN_LOGON", CIUKI_NETWORK_DOMAIN_LOGON, 13u},
    {"constant.CIUKI_NETWORK_SECURITY", CIUKI_NETWORK_SECURITY, 14u},
    {"constant.NET_LOGON_CONTROL", NET_LOGON_CONTROL, 17160u},
    {"constant.CIUKI_NETWORK_LOGON_REQUIRE", CIUKI_NETWORK_LOGON_REQUIRE, 4u},
    {"constant.CIUKI_NETWORK_LOGON_SYNC", CIUKI_NETWORK_LOGON_SYNC, 8u},
    {"constant.CIUKI_NETWORK_LOGON_PREPARE", CIUKI_NETWORK_LOGON_PREPARE, 1u},
    {"constant.CIUKI_NETWORK_LOGON_BIND", CIUKI_NETWORK_LOGON_BIND, 2u},
    {"constant.CIUKI_NETWORK_LOGON_QUERY", CIUKI_NETWORK_LOGON_QUERY, 3u},
    {"constant.CIUKI_NETWORK_LOGON_READ", CIUKI_NETWORK_LOGON_READ, 4u},
    {"constant.CIUKI_NETWORK_LOGON_FINISH", CIUKI_NETWORK_LOGON_FINISH, 5u},
    {"constant.CIUKI_NETWORK_LOGON_CANCEL", CIUKI_NETWORK_LOGON_CANCEL, 6u},
    {"constant.CIUKI_NETWORK_LOGON_PROMPT", CIUKI_NETWORK_LOGON_PROMPT, 7u},
    {"constant.CIUKI_NETWORK_LOGON_KEY", CIUKI_NETWORK_LOGON_KEY, 8u},
    {"constant.CIUKI_NETWORK_LOGON_KEY_BYTES", CIUKI_NETWORK_LOGON_KEY_BYTES, 32u},
    {"constant.CIUKI_NETWORK_LOGON_REKEY", CIUKI_NETWORK_LOGON_REKEY, 9u},
    {"constant.CIUKI_NETWORK_REKEY_PREPARE", CIUKI_NETWORK_REKEY_PREPARE, 1u},
    {"constant.CIUKI_NETWORK_REKEY_COMMIT", CIUKI_NETWORK_REKEY_COMMIT, 2u},
    {"constant.CIUKI_NETWORK_REKEY_ABANDON", CIUKI_NETWORK_REKEY_ABANDON, 3u},
    {"constant.CIUKI_NETWORK_LOGON_NONE", CIUKI_NETWORK_LOGON_NONE, 0u},
    {"constant.CIUKI_NETWORK_LOGON_VALIDATED", CIUKI_NETWORK_LOGON_VALIDATED, 1u},
    {"constant.CIUKI_NETWORK_LOGON_PASSWORD", CIUKI_NETWORK_LOGON_PASSWORD, 2u},
    {"constant.CIUKI_NETWORK_LOGON_UNAVAILABLE", CIUKI_NETWORK_LOGON_UNAVAILABLE, 3u},
    {"constant.CIUKI_NETWORK_LOGON_SCRIPT_MAX", CIUKI_NETWORK_LOGON_SCRIPT_MAX, 65536u},
    {"sizeof.ciuki_network_logon", sizeof(struct ciuki_network_logon), 2232u},
    {"alignof.ciuki_network_logon", _Alignof(struct ciuki_network_logon), 4u},
    {"offsetof.ciuki_network_logon.version", __builtin_offsetof(struct ciuki_network_logon, version), 0u},
    {"offsetof.ciuki_network_logon.size", __builtin_offsetof(struct ciuki_network_logon, size), 4u},
    {"offsetof.ciuki_network_logon.operation", __builtin_offsetof(struct ciuki_network_logon, operation), 8u},
    {"offsetof.ciuki_network_logon.uid", __builtin_offsetof(struct ciuki_network_logon, uid), 12u},
    {"offsetof.ciuki_network_logon.session", __builtin_offsetof(struct ciuki_network_logon, session), 16u},
    {"offsetof.ciuki_network_logon.attempt_lo", __builtin_offsetof(struct ciuki_network_logon, attempt_lo), 20u},
    {"offsetof.ciuki_network_logon.attempt_hi", __builtin_offsetof(struct ciuki_network_logon, attempt_hi), 24u},
    {"offsetof.ciuki_network_logon.flags", __builtin_offsetof(struct ciuki_network_logon, flags), 28u},
    {"offsetof.ciuki_network_logon.state", __builtin_offsetof(struct ciuki_network_logon, state), 32u},
    {"offsetof.ciuki_network_logon.error", __builtin_offsetof(struct ciuki_network_logon, error), 36u},
    {"offsetof.ciuki_network_logon.offset", __builtin_offsetof(struct ciuki_network_logon, offset), 40u},
    {"offsetof.ciuki_network_logon.length", __builtin_offsetof(struct ciuki_network_logon, length), 44u},
    {"offsetof.ciuki_network_logon.total", __builtin_offsetof(struct ciuki_network_logon, total), 48u},
    {"offsetof.ciuki_network_logon.controller", __builtin_offsetof(struct ciuki_network_logon, controller), 52u},
    {"offsetof.ciuki_network_logon.user", __builtin_offsetof(struct ciuki_network_logon, user), 308u},
    {"offsetof.ciuki_network_logon.password", __builtin_offsetof(struct ciuki_network_logon, password), 436u},
    {"offsetof.ciuki_network_logon.script", __builtin_offsetof(struct ciuki_network_logon, script), 948u},
    {"offsetof.ciuki_network_logon.data", __builtin_offsetof(struct ciuki_network_logon, data), 1208u},
    {"constant.CIUKI_NETWORK_CACHE_SHARE", CIUKI_NETWORK_CACHE_SHARE, 6u},
    {"constant.CIUKI_NETWORK_CACHE_ANY", CIUKI_NETWORK_CACHE_ANY, 256u},
    {"constant.NET_PRINT_SOURCE", NET_PRINT_SOURCE, 17162u},
    {"constant.CIUKI_PRINT_SOURCE_VERSION", CIUKI_PRINT_SOURCE_VERSION, 1u},
    {"constant.CIUKI_PRINT_SOURCE_OPEN", CIUKI_PRINT_SOURCE_OPEN, 1u},
    {"constant.CIUKI_PRINT_SOURCE_SNAPSHOT", CIUKI_PRINT_SOURCE_SNAPSHOT, 2u},
    {"constant.CIUKI_PRINT_SOURCE_READ", CIUKI_PRINT_SOURCE_READ, 3u},
    {"sizeof.ciuki_print_source", sizeof(struct ciuki_print_source), 33400u},
    {"alignof.ciuki_print_source", _Alignof(struct ciuki_print_source), 4u},
    {"offsetof.ciuki_print_source.version", __builtin_offsetof(struct ciuki_print_source, version), 0u},
    {"offsetof.ciuki_print_source.size", __builtin_offsetof(struct ciuki_print_source, size), 4u},
    {"offsetof.ciuki_print_source.operation", __builtin_offsetof(struct ciuki_print_source, operation), 8u},
    {"offsetof.ciuki_print_source.fd", __builtin_offsetof(struct ciuki_print_source, fd), 12u},
    {"offsetof.ciuki_print_source.timeout_ms", __builtin_offsetof(struct ciuki_print_source, timeout_ms), 16u},
    {"offsetof.ciuki_print_source.bytes", __builtin_offsetof(struct ciuki_print_source, bytes), 20u},
    {"offsetof.ciuki_print_source.offset", __builtin_offsetof(struct ciuki_print_source, offset), 24u},
    {"offsetof.ciuki_print_source.file_bytes", __builtin_offsetof(struct ciuki_print_source, file_bytes), 32u},
    {"offsetof.ciuki_print_source.last_write", __builtin_offsetof(struct ciuki_print_source, last_write), 40u},
    {"offsetof.ciuki_print_source.attributes", __builtin_offsetof(struct ciuki_print_source, attributes), 48u},
    {"offsetof.ciuki_print_source.reserved", __builtin_offsetof(struct ciuki_print_source, reserved), 52u},
    {"offsetof.ciuki_print_source.path", __builtin_offsetof(struct ciuki_print_source, path), 56u},
    {"offsetof.ciuki_print_source.data", __builtin_offsetof(struct ciuki_print_source, data), 632u},
    {"constant.NET_PRINT_DISCOVER", NET_PRINT_DISCOVER, 17161u},
    {"constant.CIUKI_PRINT_DISCOVERY_VERSION", CIUKI_PRINT_DISCOVERY_VERSION, 1u},
    {"constant.CIUKI_PRINT_DISCOVERY_NT", CIUKI_PRINT_DISCOVERY_NT, 1u},
    {"constant.CIUKI_PRINT_DISCOVERY_WIN98", CIUKI_PRINT_DISCOVERY_WIN98, 2u},
    {"constant.CIUKI_PRINT_DISCOVERY_FILES", CIUKI_PRINT_DISCOVERY_FILES, 1u},
    {"constant.CIUKI_PRINT_DISCOVERY_MODEL_ONLY", CIUKI_PRINT_DISCOVERY_MODEL_ONLY, 2u},
    {"sizeof.ciuki_print_discovery", sizeof(struct ciuki_print_discovery), 9756u},
    {"alignof.ciuki_print_discovery", _Alignof(struct ciuki_print_discovery), 4u},
    {"offsetof.ciuki_print_discovery.version", __builtin_offsetof(struct ciuki_print_discovery, version), 0u},
    {"offsetof.ciuki_print_discovery.size", __builtin_offsetof(struct ciuki_print_discovery, size), 4u},
    {"offsetof.ciuki_print_discovery.kind", __builtin_offsetof(struct ciuki_print_discovery, kind), 8u},
    {"offsetof.ciuki_print_discovery.result", __builtin_offsetof(struct ciuki_print_discovery, result), 12u},
    {"offsetof.ciuki_print_discovery.target", __builtin_offsetof(struct ciuki_print_discovery, target), 16u},
    {"offsetof.ciuki_print_discovery.timeout_ms", __builtin_offsetof(struct ciuki_print_discovery, timeout_ms), 528u},
    {"offsetof.ciuki_print_discovery.revision", __builtin_offsetof(struct ciuki_print_discovery, revision), 532u},
    {"offsetof.ciuki_print_discovery.model", __builtin_offsetof(struct ciuki_print_discovery, model), 536u},
    {"offsetof.ciuki_print_discovery.environment", __builtin_offsetof(struct ciuki_print_discovery, environment), 664u},
    {"offsetof.ciuki_print_discovery.source", __builtin_offsetof(struct ciuki_print_discovery, source), 696u},
    {"offsetof.ciuki_print_discovery.driver", __builtin_offsetof(struct ciuki_print_discovery, driver), 1208u},
    {"offsetof.ciuki_print_discovery.data", __builtin_offsetof(struct ciuki_print_discovery, data), 1272u},
    {"offsetof.ciuki_print_discovery.config", __builtin_offsetof(struct ciuki_print_discovery, config), 1336u},
    {"offsetof.ciuki_print_discovery.help", __builtin_offsetof(struct ciuki_print_discovery, help), 1400u},
    {"offsetof.ciuki_print_discovery.monitor", __builtin_offsetof(struct ciuki_print_discovery, monitor), 1464u},
    {"offsetof.ciuki_print_discovery.datatype", __builtin_offsetof(struct ciuki_print_discovery, datatype), 1528u},
    {"offsetof.ciuki_print_discovery.count", __builtin_offsetof(struct ciuki_print_discovery, count), 1560u},
    {"offsetof.ciuki_print_discovery.files", __builtin_offsetof(struct ciuki_print_discovery, files), 1564u},
    {"rows.ciuki_print_discovery.files", sizeof(((struct ciuki_print_discovery *)0)->files) / sizeof(((struct ciuki_print_discovery *)0)->files[0]), 128u},
    {"components.ciuki_print_discovery.files", sizeof(((struct ciuki_print_discovery *)0)->files[0]), 64u},
    {"strideof.ciuki_print_discovery.files", sizeof(((struct ciuki_print_discovery *)0)->files[0]), 64u},
    {"sizeof.ciuki_network_mapping", sizeof(struct ciuki_network_mapping), 1452u},
    {"alignof.ciuki_network_mapping", _Alignof(struct ciuki_network_mapping), 4u},
    {"offsetof.ciuki_network_mapping.version", __builtin_offsetof(struct ciuki_network_mapping, version), 0u},
    {"offsetof.ciuki_network_mapping.size", __builtin_offsetof(struct ciuki_network_mapping, size), 4u},
    {"offsetof.ciuki_network_mapping.operation", __builtin_offsetof(struct ciuki_network_mapping, operation), 8u},
    {"offsetof.ciuki_network_mapping.flags", __builtin_offsetof(struct ciuki_network_mapping, flags), 12u},
    {"offsetof.ciuki_network_mapping.letter", __builtin_offsetof(struct ciuki_network_mapping, letter), 16u},
    {"offsetof.ciuki_network_mapping.index", __builtin_offsetof(struct ciuki_network_mapping, index), 20u},
    {"offsetof.ciuki_network_mapping.connected", __builtin_offsetof(struct ciuki_network_mapping, connected), 24u},
    {"offsetof.ciuki_network_mapping.target", __builtin_offsetof(struct ciuki_network_mapping, target), 28u},
    {"offsetof.ciuki_network_mapping.user", __builtin_offsetof(struct ciuki_network_mapping, user), 1068u},
    {"offsetof.ciuki_network_mapping.domain", __builtin_offsetof(struct ciuki_network_mapping, domain), 1196u},
    {"offsetof.ciuki_network_mapping.password", __builtin_offsetof(struct ciuki_network_mapping, password), 1324u},
    {"constant.NET_PROVIDER_ADMIN", NET_PROVIDER_ADMIN, 17157u},
    {"constant.NET_NETBIOS", NET_NETBIOS, 17158u},
    {"constant.CIUKI_NETBIOS_VERSION", CIUKI_NETBIOS_VERSION, 1u},
    {"constant.CIUKI_NETBIOS_RESOLVE", CIUKI_NETBIOS_RESOLVE, 126u},
    {"constant.CIUKI_NETBIOS_SESSION_PORT", CIUKI_NETBIOS_SESSION_PORT, 139u},
    {"constant.CIUKI_NETBIOS_RETARGET_PORT", CIUKI_NETBIOS_RETARGET_PORT, 7139u},
    {"sizeof.ciuki_netbios_ncb", sizeof(struct ciuki_netbios_ncb), 72u},
    {"alignof.ciuki_netbios_ncb", _Alignof(struct ciuki_netbios_ncb), 4u},
    {"offsetof.ciuki_netbios_ncb.version", __builtin_offsetof(struct ciuki_netbios_ncb, version), 0u},
    {"offsetof.ciuki_netbios_ncb.size", __builtin_offsetof(struct ciuki_netbios_ncb, size), 4u},
    {"offsetof.ciuki_netbios_ncb.buffer", __builtin_offsetof(struct ciuki_netbios_ncb, buffer), 8u},
    {"offsetof.ciuki_netbios_ncb.length", __builtin_offsetof(struct ciuki_netbios_ncb, length), 12u},
    {"offsetof.ciuki_netbios_ncb.buffer2", __builtin_offsetof(struct ciuki_netbios_ncb, buffer2), 16u},
    {"offsetof.ciuki_netbios_ncb.length2", __builtin_offsetof(struct ciuki_netbios_ncb, length2), 20u},
    {"offsetof.ciuki_netbios_ncb.tag", __builtin_offsetof(struct ciuki_netbios_ncb, tag), 24u},
    {"offsetof.ciuki_netbios_ncb.cancel", __builtin_offsetof(struct ciuki_netbios_ncb, cancel), 28u},
    {"offsetof.ciuki_netbios_ncb.command", __builtin_offsetof(struct ciuki_netbios_ncb, command), 32u},
    {"offsetof.ciuki_netbios_ncb.retcode", __builtin_offsetof(struct ciuki_netbios_ncb, retcode), 33u},
    {"offsetof.ciuki_netbios_ncb.lsn", __builtin_offsetof(struct ciuki_netbios_ncb, lsn), 34u},
    {"offsetof.ciuki_netbios_ncb.num", __builtin_offsetof(struct ciuki_netbios_ncb, num), 35u},
    {"offsetof.ciuki_netbios_ncb.lana", __builtin_offsetof(struct ciuki_netbios_ncb, lana), 36u},
    {"offsetof.ciuki_netbios_ncb.rto", __builtin_offsetof(struct ciuki_netbios_ncb, rto), 37u},
    {"offsetof.ciuki_netbios_ncb.sto", __builtin_offsetof(struct ciuki_netbios_ncb, sto), 38u},
    {"offsetof.ciuki_netbios_ncb.reserved", __builtin_offsetof(struct ciuki_netbios_ncb, reserved), 39u},
    {"offsetof.ciuki_netbios_ncb.callname", __builtin_offsetof(struct ciuki_netbios_ncb, callname), 40u},
    {"offsetof.ciuki_netbios_ncb.name", __builtin_offsetof(struct ciuki_netbios_ncb, name), 56u},
    /* fx-bc-net7 (NW-6): #PRE preload of the shared name cache. */
    {"constant.CIUKI_NETBIOS_PRELOAD", CIUKI_NETBIOS_PRELOAD, 0x7du},
    {"constant.CIUKI_NETBIOS_PRELOAD_MAX", CIUKI_NETBIOS_PRELOAD_MAX, 32u},
    {"sizeof.ciuki_netbios_preload", sizeof(struct ciuki_netbios_preload), 24u},
    {"alignof.ciuki_netbios_preload", _Alignof(struct ciuki_netbios_preload), 4u},
    {"offsetof.ciuki_netbios_preload.name", __builtin_offsetof(struct ciuki_netbios_preload, name), 0u},
    {"offsetof.ciuki_netbios_preload.address", __builtin_offsetof(struct ciuki_netbios_preload, address), 16u},
    {"offsetof.ciuki_netbios_preload.group", __builtin_offsetof(struct ciuki_netbios_preload, group), 20u},
    {"constant.CIUKI_NETWORK_ADMIN_GET", CIUKI_NETWORK_ADMIN_GET, 0u},
    {"constant.CIUKI_NETWORK_ADMIN_SET", CIUKI_NETWORK_ADMIN_SET, 1u},
    {"constant.CIUKI_NETWORK_ADMIN_PASSWORD", CIUKI_NETWORK_ADMIN_PASSWORD, 2u},
    {"constant.CIUKI_NETWORK_CLIENT", CIUKI_NETWORK_CLIENT, 1u},
    {"constant.CIUKI_NETWORK_TCPIP", CIUKI_NETWORK_TCPIP, 2u},
    {"offsetof.ciuki_network_admin.version", __builtin_offsetof(struct ciuki_network_admin, version), 0u},
    {"offsetof.ciuki_network_admin.size", __builtin_offsetof(struct ciuki_network_admin, size), 4u},
    {"offsetof.ciuki_network_admin.operation", __builtin_offsetof(struct ciuki_network_admin, operation), 8u},
    {"offsetof.ciuki_network_admin.generation", __builtin_offsetof(struct ciuki_network_admin, generation), 12u},
    {"offsetof.ciuki_network_admin.installed", __builtin_offsetof(struct ciuki_network_admin, installed), 16u},
    {"offsetof.ciuki_network_admin.bindings", __builtin_offsetof(struct ciuki_network_admin, bindings), 20u},
    {"offsetof.ciuki_network_admin.server", __builtin_offsetof(struct ciuki_network_admin, server), 24u},
    {"offsetof.ciuki_network_admin.user", __builtin_offsetof(struct ciuki_network_admin, user), 280u},
    {"offsetof.ciuki_network_admin.old_password", __builtin_offsetof(struct ciuki_network_admin, old_password), 408u},
    {"offsetof.ciuki_network_admin.password", __builtin_offsetof(struct ciuki_network_admin, password), 424u},
    {"sizeof.ciuki_network_admin", sizeof(struct ciuki_network_admin), 516u},
    {"offsetof.ciuki_network_admin.wins_mode", __builtin_offsetof(struct ciuki_network_admin, wins_mode), 440u},
    {"offsetof.ciuki_network_admin.wins", __builtin_offsetof(struct ciuki_network_admin, wins), 444u},
    {"offsetof.ciuki_network_admin.scope", __builtin_offsetof(struct ciuki_network_admin, scope), 452u},
    {"alignof.ciuki_network_admin", _Alignof(struct ciuki_network_admin), 4u},
    {"offsetof.ciuki_network_admin2.head", __builtin_offsetof(struct ciuki_network_admin2, head), 0u},
    {"offsetof.ciuki_network_admin2.sharing_bindings", __builtin_offsetof(struct ciuki_network_admin2, sharing_bindings), 516u},
    {"offsetof.ciuki_network_admin2.primary_logon", __builtin_offsetof(struct ciuki_network_admin2, primary_logon), 520u},
    {"offsetof.ciuki_network_admin2.logon_flags", __builtin_offsetof(struct ciuki_network_admin2, logon_flags), 524u},
    {"offsetof.ciuki_network_admin2.logon_domain", __builtin_offsetof(struct ciuki_network_admin2, logon_domain), 528u},
    {"offsetof.ciuki_network_admin2.node_type", __builtin_offsetof(struct ciuki_network_admin2, node_type), 544u},
    {"sizeof.ciuki_network_admin2", sizeof(struct ciuki_network_admin2), 548u},
    {"alignof.ciuki_network_admin2", _Alignof(struct ciuki_network_admin2), 4u},
    {"constant.CIUKI_NETWORK_ADMIN_VERSION2", CIUKI_NETWORK_ADMIN_VERSION2, 2u},
    {"constant.CIUKI_NETWORK_LOGON_WINDOWS", CIUKI_NETWORK_LOGON_WINDOWS, 0u},
    {"constant.CIUKI_NETWORK_LOGON_CLIENT", CIUKI_NETWORK_LOGON_CLIENT, 1u},
    {"constant.CIUKI_NETWORK_LOGON_DOMAIN", CIUKI_NETWORK_LOGON_DOMAIN, 1u},
    {"constant.CIUKI_NETWORK_LOGON_RESTORE", CIUKI_NETWORK_LOGON_RESTORE, 2u},
    {"alignof.ciuki_net_control", _Alignof(struct ciuki_net_control), 4u},
    {"constant.CIUKI_NETCTL_GET", CIUKI_NETCTL_GET, 0u},
    {"constant.CIUKI_NETCTL_RELEASE", CIUKI_NETCTL_RELEASE, 3u},
    {"constant.CIUKI_NETCTL_RENEW", CIUKI_NETCTL_RENEW, 2u},
    {"constant.CIUKI_NETCTL_SET", CIUKI_NETCTL_SET, 1u},
    {"constant.CIUKI_NETCTL_VERSION", CIUKI_NETCTL_VERSION, 1u},
    {"constant.CIUKI_IPX_FRAME_RAW", CIUKI_IPX_FRAME_RAW, 0u},
    {"constant.CIUKI_IPX_FRAME_LLC", CIUKI_IPX_FRAME_LLC, 1u},
    {"constant.CIUKI_IPX_FRAME_II", CIUKI_IPX_FRAME_II, 2u},
    {"constant.CIUKI_IPX_FRAME_SNAP", CIUKI_IPX_FRAME_SNAP, 3u},
    {"constant.CIUKI_IPX_FRAME_AUTO", CIUKI_IPX_FRAME_AUTO, 4u},
    {"constant.CIUKI_SYSTEM_SETTING_IPX_FRAME", CIUKI_SYSTEM_SETTING_IPX_FRAME, 6u},
    {"offsetof.ciuki_net_control.ipx_frame_type", __builtin_offsetof(struct ciuki_net_control, ipx_frame_type), 388u},
    {"constant.CIUKI_NET_MEDIA_10", CIUKI_NET_MEDIA_10, 2u},
    {"constant.CIUKI_NET_MEDIA_100", CIUKI_NET_MEDIA_100, 4u},
    {"constant.CIUKI_NET_MEDIA_AUTO", CIUKI_NET_MEDIA_AUTO, 1u},
    {"offsetof.ciuki_net_control.address", __builtin_offsetof(struct ciuki_net_control, address), 320u},
    {"offsetof.ciuki_net_control.config", __builtin_offsetof(struct ciuki_net_control, config), 16u},
    {"offsetof.ciuki_net_control.count", __builtin_offsetof(struct ciuki_net_control, count), 12u},
    {"offsetof.ciuki_net_control.dns", __builtin_offsetof(struct ciuki_net_control, dns), 332u},
    {"offsetof.ciuki_net_control.driver", __builtin_offsetof(struct ciuki_net_control, driver), 256u},
    {"offsetof.ciuki_net_control.duplex", __builtin_offsetof(struct ciuki_net_control, duplex), 316u},
    {"offsetof.ciuki_net_control.gateway", __builtin_offsetof(struct ciuki_net_control, gateway), 328u},
    {"offsetof.ciuki_net_control.generation", __builtin_offsetof(struct ciuki_net_control, generation), 384u},
    {"offsetof.ciuki_net_control.index", __builtin_offsetof(struct ciuki_net_control, index), 8u},
    {"offsetof.ciuki_net_control.io_base", __builtin_offsetof(struct ciuki_net_control, io_base), 292u},
    {"offsetof.ciuki_net_control.irq", __builtin_offsetof(struct ciuki_net_control, irq), 288u},
    {"offsetof.ciuki_net_control.lease_remaining", __builtin_offsetof(struct ciuki_net_control, lease_remaining), 348u},
    {"offsetof.ciuki_net_control.lease_seconds", __builtin_offsetof(struct ciuki_net_control, lease_seconds), 344u},
    {"offsetof.ciuki_net_control.link", __builtin_offsetof(struct ciuki_net_control, link), 300u},
    {"offsetof.ciuki_net_control.mac", __builtin_offsetof(struct ciuki_net_control, mac), 272u},
    {"offsetof.ciuki_net_control.mask", __builtin_offsetof(struct ciuki_net_control, mask), 324u},
    {"offsetof.ciuki_net_control.media_caps", __builtin_offsetof(struct ciuki_net_control, media_caps), 308u},
    {"offsetof.ciuki_net_control.mmio_base", __builtin_offsetof(struct ciuki_net_control, mmio_base), 296u},
    {"offsetof.ciuki_net_control.name", __builtin_offsetof(struct ciuki_net_control, name), 248u},
    {"offsetof.ciuki_net_control.pci_device", __builtin_offsetof(struct ciuki_net_control, pci_device), 284u},
    {"offsetof.ciuki_net_control.pci_vendor", __builtin_offsetof(struct ciuki_net_control, pci_vendor), 280u},
    {"offsetof.ciuki_net_control.reserved", __builtin_offsetof(struct ciuki_net_control, reserved), 392u},
    {"offsetof.ciuki_net_control.reserved0", __builtin_offsetof(struct ciuki_net_control, reserved0), 278u},
    {"offsetof.ciuki_net_control.rx_errors", __builtin_offsetof(struct ciuki_net_control, rx_errors), 368u},
    {"offsetof.ciuki_net_control.rx_packets", __builtin_offsetof(struct ciuki_net_control, rx_packets), 352u},
    {"offsetof.ciuki_net_control.size", __builtin_offsetof(struct ciuki_net_control, size), 4u},
    {"offsetof.ciuki_net_control.speed", __builtin_offsetof(struct ciuki_net_control, speed), 312u},
    {"offsetof.ciuki_net_control.state", __builtin_offsetof(struct ciuki_net_control, state), 304u},
    {"offsetof.ciuki_net_control.tx_errors", __builtin_offsetof(struct ciuki_net_control, tx_errors), 376u},
    {"offsetof.ciuki_net_control.tx_packets", __builtin_offsetof(struct ciuki_net_control, tx_packets), 360u},
    {"offsetof.ciuki_net_control.version", __builtin_offsetof(struct ciuki_net_control, version), 0u},
    {"sizeof.ciuki_net_control", sizeof(struct ciuki_net_control), 400u},
    {"constant.NET_GET_COUNTERS", NET_GET_COUNTERS, 17156u},
    {"sizeof.ciuki_net_counters", sizeof(struct ciuki_net_counters), 104u},
    {"alignof.ciuki_net_counters", _Alignof(struct ciuki_net_counters), 4u},
    {"offsetof.ciuki_net_counters.version", __builtin_offsetof(struct ciuki_net_counters, version), 0u},
    {"offsetof.ciuki_net_counters.size", __builtin_offsetof(struct ciuki_net_counters, size), 4u},
    {"offsetof.ciuki_net_counters.index", __builtin_offsetof(struct ciuki_net_counters, index), 8u},
    {"offsetof.ciuki_net_counters.count", __builtin_offsetof(struct ciuki_net_counters, count), 12u},
    {"offsetof.ciuki_net_counters.rx_bytes", __builtin_offsetof(struct ciuki_net_counters, rx_bytes), 16u},
    {"offsetof.ciuki_net_counters.tx_bytes", __builtin_offsetof(struct ciuki_net_counters, tx_bytes), 24u},
    {"offsetof.ciuki_net_counters.rx_unicast", __builtin_offsetof(struct ciuki_net_counters, rx_unicast), 32u},
    {"offsetof.ciuki_net_counters.tx_unicast", __builtin_offsetof(struct ciuki_net_counters, tx_unicast), 40u},
    {"offsetof.ciuki_net_counters.rx_nonunicast", __builtin_offsetof(struct ciuki_net_counters, rx_nonunicast), 48u},
    {"offsetof.ciuki_net_counters.tx_nonunicast", __builtin_offsetof(struct ciuki_net_counters, tx_nonunicast), 56u},
    {"offsetof.ciuki_net_counters.rx_discards", __builtin_offsetof(struct ciuki_net_counters, rx_discards), 64u},
    {"offsetof.ciuki_net_counters.tx_discards", __builtin_offsetof(struct ciuki_net_counters, tx_discards), 72u},
    {"offsetof.ciuki_net_counters.rx_errors", __builtin_offsetof(struct ciuki_net_counters, rx_errors), 80u},
    {"offsetof.ciuki_net_counters.tx_errors", __builtin_offsetof(struct ciuki_net_counters, tx_errors), 88u},
    {"offsetof.ciuki_net_counters.rx_unknown", __builtin_offsetof(struct ciuki_net_counters, rx_unknown), 96u},
    {"constant.CIUKI_NETWORK_BROWSE", CIUKI_NETWORK_BROWSE, 6u},
    {"constant.CIUKI_NETWORK_PRINT", CIUKI_NETWORK_PRINT, 8u},
    {"constant.NET_QUERY_DRIVER_PACK", NET_QUERY_DRIVER_PACK, 0x4302u},
    {"constant.CIUKI_DRIVER_PACK_VERSION", CIUKI_DRIVER_PACK_VERSION, 1u},
    {"constant.CIUKI_DRIVER_PACK_BUSY_RESTART", CIUKI_DRIVER_PACK_BUSY_RESTART, 2u},   /* fx-ndis round 33 */
    {"sizeof.ciuki_driver_pack_query", sizeof(struct ciuki_driver_pack_query), 120u},
    {"alignof.ciuki_driver_pack_query", _Alignof(struct ciuki_driver_pack_query), 4u},
    {"offsetof.ciuki_driver_pack_query.version", __builtin_offsetof(struct ciuki_driver_pack_query, version), 0u},
    {"offsetof.ciuki_driver_pack_query.size", __builtin_offsetof(struct ciuki_driver_pack_query, size), 4u},
    {"offsetof.ciuki_driver_pack_query.bus", __builtin_offsetof(struct ciuki_driver_pack_query, bus), 8u},
    {"offsetof.ciuki_driver_pack_query.slot", __builtin_offsetof(struct ciuki_driver_pack_query, slot), 12u},
    {"offsetof.ciuki_driver_pack_query.function", __builtin_offsetof(struct ciuki_driver_pack_query, function), 16u},
    {"offsetof.ciuki_driver_pack_query.vendor", __builtin_offsetof(struct ciuki_driver_pack_query, vendor), 20u},
    {"offsetof.ciuki_driver_pack_query.device", __builtin_offsetof(struct ciuki_driver_pack_query, device), 24u},
    {"offsetof.ciuki_driver_pack_query.sub_vendor", __builtin_offsetof(struct ciuki_driver_pack_query, sub_vendor), 28u},
    {"offsetof.ciuki_driver_pack_query.sub_device", __builtin_offsetof(struct ciuki_driver_pack_query, sub_device), 32u},
    {"offsetof.ciuki_driver_pack_query.revision", __builtin_offsetof(struct ciuki_driver_pack_query, revision), 36u},
    {"offsetof.ciuki_driver_pack_query.binary_hash", __builtin_offsetof(struct ciuki_driver_pack_query, binary_hash), 40u},
    {"offsetof.ciuki_driver_pack_query.package_seal", __builtin_offsetof(struct ciuki_driver_pack_query, package_seal), 72u},
    {"offsetof.ciuki_driver_pack_query.qualified", __builtin_offsetof(struct ciuki_driver_pack_query, qualified), 104u},
    {"offsetof.ciuki_driver_pack_query.busy", __builtin_offsetof(struct ciuki_driver_pack_query, busy), 108u},
    {"offsetof.ciuki_driver_pack_query.reserved", __builtin_offsetof(struct ciuki_driver_pack_query, reserved), 112u},
    /* f1-26: optional display-grant accelerator, literal wire contract. */
    {"constant.CIUKI_SYS_DISPLAY_ACCEL", CIUKI_SYS_DISPLAY_ACCEL, 77u},
    {"sizeof.ciuki_present2d", sizeof(struct ciuki_present2d), 60u},
    {"alignof.ciuki_present2d", _Alignof(struct ciuki_present2d), 4u},
    {"offsetof.ciuki_present2d.size", __builtin_offsetof(struct ciuki_present2d,size), 0u},
    {"offsetof.ciuki_present2d.operation", __builtin_offsetof(struct ciuki_present2d,operation), 4u},
    {"offsetof.ciuki_present2d.id", __builtin_offsetof(struct ciuki_present2d,id), 8u},
    {"offsetof.ciuki_present2d.source", __builtin_offsetof(struct ciuki_present2d,source), 12u},
    {"offsetof.ciuki_present2d.x", __builtin_offsetof(struct ciuki_present2d,x), 16u},
    {"offsetof.ciuki_present2d.y", __builtin_offsetof(struct ciuki_present2d,y), 20u},
    {"offsetof.ciuki_present2d.width", __builtin_offsetof(struct ciuki_present2d,width), 24u},
    {"offsetof.ciuki_present2d.height", __builtin_offsetof(struct ciuki_present2d,height), 28u},
    {"offsetof.ciuki_present2d.source_x", __builtin_offsetof(struct ciuki_present2d,source_x), 32u},
    {"offsetof.ciuki_present2d.source_y", __builtin_offsetof(struct ciuki_present2d,source_y), 36u},
    {"offsetof.ciuki_present2d.colour", __builtin_offsetof(struct ciuki_present2d,colour), 40u},
    {"offsetof.ciuki_present2d.address", __builtin_offsetof(struct ciuki_present2d,address), 44u},
    {"offsetof.ciuki_present2d.pitch", __builtin_offsetof(struct ciuki_present2d,pitch), 48u},
    {"offsetof.ciuki_present2d.primary", __builtin_offsetof(struct ciuki_present2d,primary), 52u},
    {"offsetof.ciuki_present2d.flags", __builtin_offsetof(struct ciuki_present2d,flags), 56u},
    {"constant.CIUKI_PRESENT2D_NOVSYNC", CIUKI_PRESENT2D_NOVSYNC, 1u},
    {"constant.CIUKI_PRESENT2D_DONOTWAIT", CIUKI_PRESENT2D_DONOTWAIT, 2u},
    {"constant.CIUKI_PRESENT2D_CREATE", CIUKI_PRESENT2D_CREATE, 1u},
    {"constant.CIUKI_PRESENT2D_DESTROY", CIUKI_PRESENT2D_DESTROY, 2u},
    {"constant.CIUKI_PRESENT2D_FILL", CIUKI_PRESENT2D_FILL, 3u},
    {"constant.CIUKI_PRESENT2D_COPY", CIUKI_PRESENT2D_COPY, 4u},
    {"constant.CIUKI_PRESENT2D_WRITE", CIUKI_PRESENT2D_WRITE, 5u},
    {"constant.CIUKI_PRESENT2D_READ", CIUKI_PRESENT2D_READ, 6u},
    {"constant.CIUKI_PRESENT2D_SHOW", CIUKI_PRESENT2D_SHOW, 7u},
    {"constant.CIUKI_PRESENT2D_PRIMARY", CIUKI_PRESENT2D_PRIMARY, 0u},
    {"constant.CIUKI_PRESENT2D_OFFSCREEN", CIUKI_PRESENT2D_OFFSCREEN, 1u},
    {"sizeof.ciuki_accel_request", sizeof(struct ciuki_accel_request), 308u},
    {"alignof.ciuki_accel_request", _Alignof(struct ciuki_accel_request), 4u},
    {"offsetof.ciuki_accel_request.size", __builtin_offsetof(struct ciuki_accel_request,size), 0u},
    {"offsetof.ciuki_accel_request.operation", __builtin_offsetof(struct ciuki_accel_request,operation), 4u},
    {"offsetof.ciuki_accel_request.generation", __builtin_offsetof(struct ciuki_accel_request,generation), 8u},
    {"offsetof.ciuki_accel_request.colour", __builtin_offsetof(struct ciuki_accel_request,colour), 12u},
    {"offsetof.ciuki_accel_request.background", __builtin_offsetof(struct ciuki_accel_request,background), 16u},
    {"offsetof.ciuki_accel_request.rect", __builtin_offsetof(struct ciuki_accel_request,rect), 20u},
    {"offsetof.ciuki_accel_request.pattern", __builtin_offsetof(struct ciuki_accel_request,pattern), 44u},
    {"offsetof.ciuki_accel_request.cursor_mask", __builtin_offsetof(struct ciuki_accel_request,cursor_mask), 52u},
    {"offsetof.ciuki_accel_request.cursor_image", __builtin_offsetof(struct ciuki_accel_request,cursor_image), 180u},
    /* f2-92: CIUKI_ACCEL_WRITE's source and clip share the cursor rows. */
    {"offsetof.ciuki_accel_request.write", __builtin_offsetof(struct ciuki_accel_request,write), 52u},
    {"sizeof.ciuki_accel_write", sizeof(struct ciuki_accel_write), 36u},
    {"alignof.ciuki_accel_write", _Alignof(struct ciuki_accel_write), 4u},
    {"offsetof.ciuki_accel_write.pixels_lo", __builtin_offsetof(struct ciuki_accel_write,pixels_lo), 0u},
    {"offsetof.ciuki_accel_write.pixels_hi", __builtin_offsetof(struct ciuki_accel_write,pixels_hi), 4u},
    {"offsetof.ciuki_accel_write.stride", __builtin_offsetof(struct ciuki_accel_write,stride), 8u},
    {"offsetof.ciuki_accel_write.source_width", __builtin_offsetof(struct ciuki_accel_write,source_width), 12u},
    {"offsetof.ciuki_accel_write.source_height", __builtin_offsetof(struct ciuki_accel_write,source_height), 16u},
    {"offsetof.ciuki_accel_write.clip_x", __builtin_offsetof(struct ciuki_accel_write,clip_x), 20u},
    {"offsetof.ciuki_accel_write.clip_y", __builtin_offsetof(struct ciuki_accel_write,clip_y), 24u},
    {"offsetof.ciuki_accel_write.clip_width", __builtin_offsetof(struct ciuki_accel_write,clip_width), 28u},
    {"offsetof.ciuki_accel_write.clip_height", __builtin_offsetof(struct ciuki_accel_write,clip_height), 32u},
    /* f2-52: optional QUERY output, independent literal oracle. */
    {"sizeof.ciuki_accel_info", sizeof(struct ciuki_accel_info), 40u},
    {"alignof.ciuki_accel_info", _Alignof(struct ciuki_accel_info), 4u},
    {"offsetof.ciuki_accel_info.driver", __builtin_offsetof(struct ciuki_accel_info,driver), 0u},
    {"offsetof.ciuki_accel_info.capabilities", __builtin_offsetof(struct ciuki_accel_info,capabilities), 4u},
    {"offsetof.ciuki_accel_info.quarantined", __builtin_offsetof(struct ciuki_accel_info,quarantined), 8u},
    {"offsetof.ciuki_accel_info.generation", __builtin_offsetof(struct ciuki_accel_info,generation), 12u},
    {"offsetof.ciuki_accel_info.operations", __builtin_offsetof(struct ciuki_accel_info,operations), 16u},
    {"offsetof.ciuki_accel_info.idle_waits", __builtin_offsetof(struct ciuki_accel_info,idle_waits), 24u},
    {"offsetof.ciuki_accel_info.fallbacks", __builtin_offsetof(struct ciuki_accel_info,fallbacks), 32u},
    /* f2-101: independent literals for the additive negotiated record. */
    {"constant.CIUKI_DEVICE_ACCELERATOR_ID", CIUKI_DEVICE_ACCELERATOR_ID, 196624u},
    {"constant.CIUKI_DISPLAY_ENGINE_VERSION", CIUKI_DISPLAY_ENGINE_VERSION, 1u},
    {"constant.CIUKI_ENGINE_SOFTWARE_OPERATIONS", CIUKI_ENGINE_SOFTWARE_OPERATIONS, 15u},
    {"sizeof.ciuki_display_engine_info", sizeof(struct ciuki_display_engine_info), 232u},
    {"alignof.ciuki_display_engine_info", _Alignof(struct ciuki_display_engine_info), 4u},
    {"offsetof.ciuki_display_engine_info.version", __builtin_offsetof(struct ciuki_display_engine_info, version), 0u},
    {"offsetof.ciuki_display_engine_info.size", __builtin_offsetof(struct ciuki_display_engine_info, size), 4u},
    {"offsetof.ciuki_display_engine_info.kind", __builtin_offsetof(struct ciuki_display_engine_info, kind), 8u},
    {"offsetof.ciuki_display_engine_info.capabilities", __builtin_offsetof(struct ciuki_display_engine_info, capabilities), 12u},
    {"offsetof.ciuki_display_engine_info.software_operations", __builtin_offsetof(struct ciuki_display_engine_info, software_operations), 16u},
    {"offsetof.ciuki_display_engine_info.quarantined", __builtin_offsetof(struct ciuki_display_engine_info, quarantined), 20u},
    {"offsetof.ciuki_display_engine_info.generation", __builtin_offsetof(struct ciuki_display_engine_info, generation), 24u},
    {"offsetof.ciuki_display_engine_info.ready", __builtin_offsetof(struct ciuki_display_engine_info, ready), 28u},
    {"offsetof.ciuki_display_engine_info.native_used", __builtin_offsetof(struct ciuki_display_engine_info, native_used), 32u},
    {"offsetof.ciuki_display_engine_info.cpu_ready", __builtin_offsetof(struct ciuki_display_engine_info, cpu_ready), 36u},
    {"offsetof.ciuki_display_engine_info.pci_vendor", __builtin_offsetof(struct ciuki_display_engine_info, pci_vendor), 40u},
    {"offsetof.ciuki_display_engine_info.pci_device", __builtin_offsetof(struct ciuki_display_engine_info, pci_device), 42u},
    {"offsetof.ciuki_display_engine_info.driver_id", __builtin_offsetof(struct ciuki_display_engine_info, driver_id), 44u},
    {"offsetof.ciuki_display_engine_info.display_name", __builtin_offsetof(struct ciuki_display_engine_info, display_name), 60u},
    {"offsetof.ciuki_display_engine_info.reason", __builtin_offsetof(struct ciuki_display_engine_info, reason), 108u},
    {"offsetof.ciuki_display_engine_info.native", __builtin_offsetof(struct ciuki_display_engine_info, native), 168u},
    {"offsetof.ciuki_display_engine_info.software", __builtin_offsetof(struct ciuki_display_engine_info, software), 200u},
    {"offsetof.ciuki_device_record.driver_display_name", __builtin_offsetof(struct ciuki_device_record, driver_display_name), 444u},
    {"offsetof.ciuki_device_record.accel_ready", __builtin_offsetof(struct ciuki_device_record, accel_ready), 492u},
    {"offsetof.ciuki_device_record.native_used", __builtin_offsetof(struct ciuki_device_record, native_used), 496u},
    {"offsetof.ciuki_device_record.cpu_ready", __builtin_offsetof(struct ciuki_device_record, cpu_ready), 500u},
    /* f2-41: fixed inventory contract. */
    {"constant.CIUKI_SYS_DEVICES", (uint32_t)(CIUKI_SYS_DEVICES), 76u},
    {"constant.CIUKI_DEVICES_VERSION", (uint32_t)(CIUKI_DEVICES_VERSION), 3u},
    {"constant.CIUKI_CPU_CACHE_NONE", (uint32_t)(CIUKI_CPU_CACHE_NONE), 0u},
    {"constant.CIUKI_CPU_CACHE_LEAF2", (uint32_t)(CIUKI_CPU_CACHE_LEAF2), 1u},
    {"constant.CIUKI_CPU_CACHE_EXT", (uint32_t)(CIUKI_CPU_CACHE_EXT), 2u},
    {"constant.CIUKI_DEVICES_MAX", (uint32_t)(CIUKI_DEVICES_MAX), 64u},
    {"constant.CIUKI_DEVICE_RESOURCES", (uint32_t)(CIUKI_DEVICE_RESOURCES), 8u},
    {"constant.CIUKI_DRIVERS_MAX", (uint32_t)(CIUKI_DRIVERS_MAX), 16u},
    {"constant.CIUKI_LEASES_MAX", (uint32_t)(CIUKI_LEASES_MAX), 64u},
    {"constant.CIUKI_DEVICES_TRUNCATED", (uint32_t)(CIUKI_DEVICES_TRUNCATED), 1u},
    {"constant.CIUKI_RESOURCE_UNKNOWN_SIZE", (uint32_t)(CIUKI_RESOURCE_UNKNOWN_SIZE), 1u},
    {"constant.CIUKI_DEVICE_CLASSES", (uint32_t)(CIUKI_DEVICE_CLASSES), 10u},
    {"constant.CIUKI_DEVICE_SYSTEM", (uint32_t)(CIUKI_DEVICE_SYSTEM), 0u},
    {"constant.CIUKI_DEVICE_DISPLAY", (uint32_t)(CIUKI_DEVICE_DISPLAY), 1u},
    {"constant.CIUKI_DEVICE_KEYBOARD", (uint32_t)(CIUKI_DEVICE_KEYBOARD), 2u},
    {"constant.CIUKI_DEVICE_MOUSE", (uint32_t)(CIUKI_DEVICE_MOUSE), 3u},
    {"constant.CIUKI_DEVICE_DISK", (uint32_t)(CIUKI_DEVICE_DISK), 4u},
    {"constant.CIUKI_DEVICE_CDROM", (uint32_t)(CIUKI_DEVICE_CDROM), 5u},
    {"constant.CIUKI_DEVICE_SOUND", (uint32_t)(CIUKI_DEVICE_SOUND), 6u},
    {"constant.CIUKI_DEVICE_NETWORK", (uint32_t)(CIUKI_DEVICE_NETWORK), 7u},
    {"constant.CIUKI_DEVICE_PORT", (uint32_t)(CIUKI_DEVICE_PORT), 8u},
    {"constant.CIUKI_DEVICE_READY", (uint32_t)(CIUKI_DEVICE_READY), 0u},
    {"constant.CIUKI_DEVICE_ABSENT", (uint32_t)(CIUKI_DEVICE_ABSENT), 1u},
    {"constant.CIUKI_DEVICE_QUARANTINED", (uint32_t)(CIUKI_DEVICE_QUARANTINED), 2u},
    {"constant.CIUKI_DEVICE_FIRMWARE_FIRST", (uint32_t)(CIUKI_DEVICE_FIRMWARE_FIRST), 3u},
    {"constant.CIUKI_BUS_LEGACY", (uint32_t)(CIUKI_BUS_LEGACY), 0u},
    {"constant.CIUKI_BUS_PCI", (uint32_t)(CIUKI_BUS_PCI), 1u},
    {"constant.CIUKI_BUS_LOADER", (uint32_t)(CIUKI_BUS_LOADER), 2u},
    {"constant.CIUKI_RESOURCE_IO", (uint32_t)(CIUKI_RESOURCE_IO), 0u},
    {"constant.CIUKI_RESOURCE_IRQ", (uint32_t)(CIUKI_RESOURCE_IRQ), 1u},
    {"constant.CIUKI_RESOURCE_DMA", (uint32_t)(CIUKI_RESOURCE_DMA), 2u},
    {"constant.CIUKI_RESOURCE_MEMORY", (uint32_t)(CIUKI_RESOURCE_MEMORY), 3u},
    {"sizeof.ciuki_device_resource", sizeof(struct ciuki_device_resource), 24u},
    {"alignof.ciuki_device_resource", _Alignof(struct ciuki_device_resource), 4u},
    {"offsetof.ciuki_device_resource.type", __builtin_offsetof(struct ciuki_device_resource, type), 0u},
    {"offsetof.ciuki_device_resource.flags", __builtin_offsetof(struct ciuki_device_resource, flags), 4u},
    {"offsetof.ciuki_device_resource.start", __builtin_offsetof(struct ciuki_device_resource, start), 8u},
    {"offsetof.ciuki_device_resource.end", __builtin_offsetof(struct ciuki_device_resource, end), 16u},
    {"sizeof.ciuki_device_record", sizeof(struct ciuki_device_record), 504u},
    {"alignof.ciuki_device_record", _Alignof(struct ciuki_device_record), 4u},
    {"offsetof.ciuki_device_record.id", __builtin_offsetof(struct ciuki_device_record, id), 0u},
    {"offsetof.ciuki_device_record.class_id", __builtin_offsetof(struct ciuki_device_record, class_id), 4u},
    {"offsetof.ciuki_device_record.bus_type", __builtin_offsetof(struct ciuki_device_record, bus_type), 8u},
    {"offsetof.ciuki_device_record.bus", __builtin_offsetof(struct ciuki_device_record, bus), 12u},
    {"offsetof.ciuki_device_record.slot", __builtin_offsetof(struct ciuki_device_record, slot), 16u},
    {"offsetof.ciuki_device_record.function", __builtin_offsetof(struct ciuki_device_record, function), 20u},
    {"offsetof.ciuki_device_record.vendor", __builtin_offsetof(struct ciuki_device_record, vendor), 24u},
    {"offsetof.ciuki_device_record.device", __builtin_offsetof(struct ciuki_device_record, device), 28u},
    {"offsetof.ciuki_device_record.sub_vendor", __builtin_offsetof(struct ciuki_device_record, sub_vendor), 32u},
    {"offsetof.ciuki_device_record.sub_device", __builtin_offsetof(struct ciuki_device_record, sub_device), 36u},
    {"offsetof.ciuki_device_record.pci_class", __builtin_offsetof(struct ciuki_device_record, pci_class), 40u},
    {"offsetof.ciuki_device_record.subclass", __builtin_offsetof(struct ciuki_device_record, subclass), 44u},
    {"offsetof.ciuki_device_record.prog_if", __builtin_offsetof(struct ciuki_device_record, prog_if), 48u},
    {"offsetof.ciuki_device_record.revision", __builtin_offsetof(struct ciuki_device_record, revision), 52u},
    {"offsetof.ciuki_device_record.state", __builtin_offsetof(struct ciuki_device_record, state), 56u},
    {"offsetof.ciuki_device_record.activation_seq", __builtin_offsetof(struct ciuki_device_record, activation_seq), 60u},
    {"offsetof.ciuki_device_record.generation", __builtin_offsetof(struct ciuki_device_record, generation), 64u},
    {"offsetof.ciuki_device_record.resource_count", __builtin_offsetof(struct ciuki_device_record, resource_count), 68u},
    {"offsetof.ciuki_device_record.flags", __builtin_offsetof(struct ciuki_device_record, flags), 72u},
    {"offsetof.ciuki_device_record.name", __builtin_offsetof(struct ciuki_device_record, name), 76u},
    {"offsetof.ciuki_device_record.driver", __builtin_offsetof(struct ciuki_device_record, driver), 140u},
    {"offsetof.ciuki_device_record.reason", __builtin_offsetof(struct ciuki_device_record, reason), 172u},
    {"offsetof.ciuki_device_record.resources", __builtin_offsetof(struct ciuki_device_record, resources), 252u},
    {"sizeof.ciuki_driver_record", sizeof(struct ciuki_driver_record), 136u},
    {"alignof.ciuki_driver_record", _Alignof(struct ciuki_driver_record), 4u},
    {"offsetof.ciuki_driver_record.name", __builtin_offsetof(struct ciuki_driver_record, name), 0u},
    {"offsetof.ciuki_driver_record.build", __builtin_offsetof(struct ciuki_driver_record, build), 32u},
    {"offsetof.ciuki_driver_record.policy", __builtin_offsetof(struct ciuki_driver_record, policy), 64u},
    {"offsetof.ciuki_driver_record.bound_devices", __builtin_offsetof(struct ciuki_driver_record, bound_devices), 128u},
    {"offsetof.ciuki_driver_record.state", __builtin_offsetof(struct ciuki_driver_record, state), 132u},
    {"sizeof.ciuki_device_lease", sizeof(struct ciuki_device_lease), 60u},
    {"alignof.ciuki_device_lease", _Alignof(struct ciuki_device_lease), 4u},
    {"offsetof.ciuki_device_lease.owner", __builtin_offsetof(struct ciuki_device_lease, owner), 0u},
    {"offsetof.ciuki_device_lease.type", __builtin_offsetof(struct ciuki_device_lease, type), 32u},
    {"offsetof.ciuki_device_lease.state", __builtin_offsetof(struct ciuki_device_lease, state), 36u},
    {"offsetof.ciuki_device_lease.generation", __builtin_offsetof(struct ciuki_device_lease, generation), 40u},
    {"offsetof.ciuki_device_lease.start", __builtin_offsetof(struct ciuki_device_lease, start), 44u},
    {"offsetof.ciuki_device_lease.end", __builtin_offsetof(struct ciuki_device_lease, end), 52u},
    {"sizeof.ciuki_devices_info", sizeof(struct ciuki_devices_info), 38572u},
    {"alignof.ciuki_devices_info", _Alignof(struct ciuki_devices_info), 4u},
    {"offsetof.ciuki_devices_info.version", __builtin_offsetof(struct ciuki_devices_info, version), 0u},
    {"offsetof.ciuki_devices_info.size", __builtin_offsetof(struct ciuki_devices_info, size), 4u},
    {"offsetof.ciuki_devices_info.count", __builtin_offsetof(struct ciuki_devices_info, count), 8u},
    {"offsetof.ciuki_devices_info.flags", __builtin_offsetof(struct ciuki_devices_info, flags), 12u},
    {"offsetof.ciuki_devices_info.generation", __builtin_offsetof(struct ciuki_devices_info, generation), 16u},
    {"offsetof.ciuki_devices_info.driver_count", __builtin_offsetof(struct ciuki_devices_info, driver_count), 20u},
    {"offsetof.ciuki_devices_info.lease_count", __builtin_offsetof(struct ciuki_devices_info, lease_count), 24u},
    {"offsetof.ciuki_devices_info.boot_flags", __builtin_offsetof(struct ciuki_devices_info, boot_flags), 28u},
    {"offsetof.ciuki_devices_info.input_policy", __builtin_offsetof(struct ciuki_devices_info, input_policy), 32u},
    {"offsetof.ciuki_devices_info.cpu_family", __builtin_offsetof(struct ciuki_devices_info, cpu_family), 36u},
    {"offsetof.ciuki_devices_info.cpu_model", __builtin_offsetof(struct ciuki_devices_info, cpu_model), 40u},
    {"offsetof.ciuki_devices_info.cpu_stepping", __builtin_offsetof(struct ciuki_devices_info, cpu_stepping), 44u},
    {"offsetof.ciuki_devices_info.uptime_ms", __builtin_offsetof(struct ciuki_devices_info, uptime_ms), 48u},
    {"offsetof.ciuki_devices_info.cpu_vendor", __builtin_offsetof(struct ciuki_devices_info, cpu_vendor), 56u},
    {"offsetof.ciuki_devices_info.cpu_brand", __builtin_offsetof(struct ciuki_devices_info, cpu_brand), 72u},
    {"offsetof.ciuki_devices_info.boot_options", __builtin_offsetof(struct ciuki_devices_info, boot_options), 136u},
    {"offsetof.ciuki_devices_info.devices", __builtin_offsetof(struct ciuki_devices_info, devices), 264u},
    {"offsetof.ciuki_devices_info.drivers", __builtin_offsetof(struct ciuki_devices_info, drivers), 32520u},
    {"offsetof.ciuki_devices_info.leases", __builtin_offsetof(struct ciuki_devices_info, leases), 34696u},
    {"offsetof.ciuki_devices_info.cpu_signature", __builtin_offsetof(struct ciuki_devices_info, cpu_signature), 38536u},
    {"offsetof.ciuki_devices_info.cpu_brand_index", __builtin_offsetof(struct ciuki_devices_info, cpu_brand_index), 38540u},
    {"offsetof.ciuki_devices_info.cpu_extended_max", __builtin_offsetof(struct ciuki_devices_info, cpu_extended_max), 38544u},
    {"offsetof.ciuki_devices_info.cpu_cache_source", __builtin_offsetof(struct ciuki_devices_info, cpu_cache_source), 38548u},
    {"offsetof.ciuki_devices_info.cpu_cache_l1d_kb", __builtin_offsetof(struct ciuki_devices_info, cpu_cache_l1d_kb), 38552u},
    {"offsetof.ciuki_devices_info.cpu_cache_l1i_kb", __builtin_offsetof(struct ciuki_devices_info, cpu_cache_l1i_kb), 38556u},
    {"offsetof.ciuki_devices_info.cpu_cache_l2_kb", __builtin_offsetof(struct ciuki_devices_info, cpu_cache_l2_kb), 38560u},
    {"offsetof.ciuki_devices_info.cpu_cache_l3_kb", __builtin_offsetof(struct ciuki_devices_info, cpu_cache_l3_kb), 38564u},
    {"offsetof.ciuki_devices_info.build_number", __builtin_offsetof(struct ciuki_devices_info, build_number), 38568u},
    /* fx-kmod K1 (KM13): the driver catalogue (call 76) and the control request (call 106). */
    {"constant.CIUKI_SYS_DRIVER_CONTROL", (uint32_t)(CIUKI_SYS_DRIVER_CONTROL), 106u},
    {"constant.CIUKI_DRIVER_CATALOG_VERSION", (uint32_t)(CIUKI_DRIVER_CATALOG_VERSION), 1u},
    {"constant.CIUKI_DRIVER_CATALOG_MAX", (uint32_t)(CIUKI_DRIVER_CATALOG_MAX), 96u},
    {"constant.CIUKI_DRIVER_KIND_BUILTIN", (uint32_t)(CIUKI_DRIVER_KIND_BUILTIN), 0u},
    {"constant.CIUKI_DRIVER_KIND_MODULE", (uint32_t)(CIUKI_DRIVER_KIND_MODULE), 1u},
    {"constant.CIUKI_DRIVER_LIVE", (uint32_t)(CIUKI_DRIVER_LIVE), 0u},
    {"constant.CIUKI_DRIVER_AVAILABLE", (uint32_t)(CIUKI_DRIVER_AVAILABLE), 1u},
    {"constant.CIUKI_DRIVER_LOADED", (uint32_t)(CIUKI_DRIVER_LOADED), 2u},
    {"constant.CIUKI_DRIVER_FAILED", (uint32_t)(CIUKI_DRIVER_FAILED), 3u},
    {"constant.CIUKI_DRIVER_SKIPPED", (uint32_t)(CIUKI_DRIVER_SKIPPED), 4u},
    {"constant.CIUKI_DRIVER_DEFUNCT", (uint32_t)(CIUKI_DRIVER_DEFUNCT), 5u},
    {"constant.CIUKI_DRIVER_CATALOG_TRUNCATED", (uint32_t)(CIUKI_DRIVER_CATALOG_TRUNCATED), 1u},
    {"constant.CIUKI_DRIVER_CONTROL_VERSION", (uint32_t)(CIUKI_DRIVER_CONTROL_VERSION), 1u},
    {"constant.CIUKI_DRIVER_UNLOAD_MODULE", (uint32_t)(CIUKI_DRIVER_UNLOAD_MODULE), 1u},
    {"constant.CIUKI_DRIVER_LOAD_MODULE", (uint32_t)(CIUKI_DRIVER_LOAD_MODULE), 2u},
    {"constant.CIUKI_DRIVER_UNBIND_DEVICE", (uint32_t)(CIUKI_DRIVER_UNBIND_DEVICE), 3u},
    {"constant.CIUKI_DRIVER_BIND_DEVICE", (uint32_t)(CIUKI_DRIVER_BIND_DEVICE), 4u},
    {"constant.CIUKI_DRIVER_QUERY_REQUEST", (uint32_t)(CIUKI_DRIVER_QUERY_REQUEST), 5u},
    {"constant.CIUKI_DRIVER_CANCEL_REQUEST", (uint32_t)(CIUKI_DRIVER_CANCEL_REQUEST), 6u},
    {"constant.CIUKI_DRIVER_REQ_QUEUED", (uint32_t)(CIUKI_DRIVER_REQ_QUEUED), 1u},
    {"constant.CIUKI_DRIVER_REQ_RUNNING", (uint32_t)(CIUKI_DRIVER_REQ_RUNNING), 2u},
    {"constant.CIUKI_DRIVER_REQ_DONE", (uint32_t)(CIUKI_DRIVER_REQ_DONE), 3u},
    {"constant.CIUKI_DRIVER_REQ_CANCELLED", (uint32_t)(CIUKI_DRIVER_REQ_CANCELLED), 4u},
    {"constant.CIUKI_DRIVER_REQ_EXPIRED", (uint32_t)(CIUKI_DRIVER_REQ_EXPIRED), 5u},
    {"constant.CIUKI_DRIVER_WAIT_MAX_MS", (uint32_t)(CIUKI_DRIVER_WAIT_MAX_MS), 10000u},
    {"sizeof.ciuki_driver_entry", sizeof(struct ciuki_driver_entry), 224u},
    {"alignof.ciuki_driver_entry", _Alignof(struct ciuki_driver_entry), 4u},
    {"offsetof.ciuki_driver_entry.name", __builtin_offsetof(struct ciuki_driver_entry, name), 0u},
    {"offsetof.ciuki_driver_entry.build", __builtin_offsetof(struct ciuki_driver_entry, build), 32u},
    {"offsetof.ciuki_driver_entry.policy", __builtin_offsetof(struct ciuki_driver_entry, policy), 64u},
    {"offsetof.ciuki_driver_entry.file", __builtin_offsetof(struct ciuki_driver_entry, file), 128u},
    {"offsetof.ciuki_driver_entry.reason", __builtin_offsetof(struct ciuki_driver_entry, reason), 144u},
    {"offsetof.ciuki_driver_entry.kind", __builtin_offsetof(struct ciuki_driver_entry, kind), 192u},
    {"offsetof.ciuki_driver_entry.class_id", __builtin_offsetof(struct ciuki_driver_entry, class_id), 196u},
    {"offsetof.ciuki_driver_entry.state", __builtin_offsetof(struct ciuki_driver_entry, state), 200u},
    {"offsetof.ciuki_driver_entry.bound_devices", __builtin_offsetof(struct ciuki_driver_entry, bound_devices), 204u},
    {"offsetof.ciuki_driver_entry.loads", __builtin_offsetof(struct ciuki_driver_entry, loads), 208u},
    {"offsetof.ciuki_driver_entry.unloads", __builtin_offsetof(struct ciuki_driver_entry, unloads), 212u},
    {"offsetof.ciuki_driver_entry.ro_bytes", __builtin_offsetof(struct ciuki_driver_entry, ro_bytes), 216u},
    {"offsetof.ciuki_driver_entry.rw_bytes", __builtin_offsetof(struct ciuki_driver_entry, rw_bytes), 220u},
    {"sizeof.ciuki_driver_catalog", sizeof(struct ciuki_driver_catalog), 21536u},
    {"alignof.ciuki_driver_catalog", _Alignof(struct ciuki_driver_catalog), 4u},
    {"offsetof.ciuki_driver_catalog.version", __builtin_offsetof(struct ciuki_driver_catalog, version), 0u},
    {"offsetof.ciuki_driver_catalog.size", __builtin_offsetof(struct ciuki_driver_catalog, size), 4u},
    {"offsetof.ciuki_driver_catalog.count", __builtin_offsetof(struct ciuki_driver_catalog, count), 8u},
    {"offsetof.ciuki_driver_catalog.flags", __builtin_offsetof(struct ciuki_driver_catalog, flags), 12u},
    {"offsetof.ciuki_driver_catalog.generation", __builtin_offsetof(struct ciuki_driver_catalog, generation), 16u},
    {"offsetof.ciuki_driver_catalog.reserved", __builtin_offsetof(struct ciuki_driver_catalog, reserved), 20u},
    {"offsetof.ciuki_driver_catalog.entries", __builtin_offsetof(struct ciuki_driver_catalog, entries), 32u},
    /* fx-cardbus: PC Card status and Stop, call 107 */
    {"constant.CIUKI_PCCARD_VERSION", (uint32_t)(CIUKI_PCCARD_VERSION), 1u},
    {"constant.CIUKI_PCCARD_QUERY", (uint32_t)(CIUKI_PCCARD_QUERY), 0u},
    {"constant.CIUKI_PCCARD_STOP", (uint32_t)(CIUKI_PCCARD_STOP), 1u},
    {"constant.CIUKI_PCCARD_STOP_MS", (uint32_t)(CIUKI_PCCARD_STOP_MS), 5000u},
    {"constant.CIUKI_PCCARD_SOCKETS", (uint32_t)(CIUKI_PCCARD_SOCKETS), 4u},
    {"constant.CIUKI_PCCARD_FUNCTIONS", (uint32_t)(CIUKI_PCCARD_FUNCTIONS), 4u},
    {"constant.CIUKI_PCCARD_PRESENT", (uint32_t)(CIUKI_PCCARD_PRESENT), 1u},
    {"constant.CIUKI_PCCARD_CARDBUS", (uint32_t)(CIUKI_PCCARD_CARDBUS), 2u},
    {"constant.CIUKI_PCCARD_POWERED", (uint32_t)(CIUKI_PCCARD_POWERED), 4u},
    {"constant.CIUKI_PCCARD_STOPPED", (uint32_t)(CIUKI_PCCARD_STOPPED), 8u},
    {"constant.CIUKI_PCCARD_SUSPENDED", (uint32_t)(CIUKI_PCCARD_SUSPENDED), 16u},
    {"constant.CIUKI_PCCARD_POLLED", (uint32_t)(CIUKI_PCCARD_POLLED), 32u},
    {"constant.CIUKI_PCCARD_SURPRISE", (uint32_t)(CIUKI_PCCARD_SURPRISE), 64u},
    {"constant.CIUKI_PCCARD_UNSUPPORTED", (uint32_t)(CIUKI_PCCARD_UNSUPPORTED), 128u},
    {"constant.CIUKI_PCCARD_FN_CONFIGURED", (uint32_t)(CIUKI_PCCARD_FN_CONFIGURED), 1u},
    {"constant.CIUKI_PCCARD_FN_BOUND", (uint32_t)(CIUKI_PCCARD_FN_BOUND), 2u},
    {"constant.CIUKI_PCCARD_FN_CARDBUS", (uint32_t)(CIUKI_PCCARD_FN_CARDBUS), 4u},
    {"constant.CIUKI_PCCARD_FN_RESOURCE_FAILED", (uint32_t)(CIUKI_PCCARD_FN_RESOURCE_FAILED), 8u},
    {"constant.CIUKI_PCCARD_INFO_MEMORY_MANUAL", (uint32_t)(CIUKI_PCCARD_INFO_MEMORY_MANUAL), 1u},
    {"constant.CIUKI_DEVICE_PCMCIA", (uint32_t)(CIUKI_DEVICE_PCMCIA), 9u},
    {"constant.CIUKI_BUS_PCMCIA", (uint32_t)(CIUKI_BUS_PCMCIA), 4u},
    {"constant.CIUKI_SYS_PCCARD", (uint32_t)(CIUKI_SYS_PCCARD), 107u},
    {"sizeof.ciuki_pccard_function", sizeof(struct ciuki_pccard_function), 168u},
    {"alignof.ciuki_pccard_function", _Alignof(struct ciuki_pccard_function), 4u},
    {"offsetof.ciuki_pccard_function.number", __builtin_offsetof(struct ciuki_pccard_function, number), 0u},
    {"offsetof.ciuki_pccard_function.flags", __builtin_offsetof(struct ciuki_pccard_function, flags), 4u},
    {"offsetof.ciuki_pccard_function.manf_id", __builtin_offsetof(struct ciuki_pccard_function, manf_id), 8u},
    {"offsetof.ciuki_pccard_function.card_id", __builtin_offsetof(struct ciuki_pccard_function, card_id), 12u},
    {"offsetof.ciuki_pccard_function.func_id", __builtin_offsetof(struct ciuki_pccard_function, func_id), 16u},
    {"offsetof.ciuki_pccard_function.irq", __builtin_offsetof(struct ciuki_pccard_function, irq), 20u},
    {"offsetof.ciuki_pccard_function.io_start", __builtin_offsetof(struct ciuki_pccard_function, io_start), 24u},
    {"offsetof.ciuki_pccard_function.io_end", __builtin_offsetof(struct ciuki_pccard_function, io_end), 32u},
    {"offsetof.ciuki_pccard_function.mem_start", __builtin_offsetof(struct ciuki_pccard_function, mem_start), 40u},
    {"offsetof.ciuki_pccard_function.mem_end", __builtin_offsetof(struct ciuki_pccard_function, mem_end), 56u},
    {"offsetof.ciuki_pccard_function.product", __builtin_offsetof(struct ciuki_pccard_function, product), 72u},
    {"offsetof.ciuki_pccard_function.driver", __builtin_offsetof(struct ciuki_pccard_function, driver), 136u},
    {"sizeof.ciuki_pccard_socket", sizeof(struct ciuki_pccard_socket), 764u},
    {"alignof.ciuki_pccard_socket", _Alignof(struct ciuki_pccard_socket), 4u},
    {"offsetof.ciuki_pccard_socket.number", __builtin_offsetof(struct ciuki_pccard_socket, number), 0u},
    {"offsetof.ciuki_pccard_socket.flags", __builtin_offsetof(struct ciuki_pccard_socket, flags), 4u},
    {"offsetof.ciuki_pccard_socket.bus", __builtin_offsetof(struct ciuki_pccard_socket, bus), 8u},
    {"offsetof.ciuki_pccard_socket.devfn", __builtin_offsetof(struct ciuki_pccard_socket, devfn), 12u},
    {"offsetof.ciuki_pccard_socket.vendor", __builtin_offsetof(struct ciuki_pccard_socket, vendor), 16u},
    {"offsetof.ciuki_pccard_socket.device", __builtin_offsetof(struct ciuki_pccard_socket, device), 20u},
    {"offsetof.ciuki_pccard_socket.sub_vendor", __builtin_offsetof(struct ciuki_pccard_socket, sub_vendor), 24u},
    {"offsetof.ciuki_pccard_socket.sub_device", __builtin_offsetof(struct ciuki_pccard_socket, sub_device), 28u},
    {"offsetof.ciuki_pccard_socket.irq", __builtin_offsetof(struct ciuki_pccard_socket, irq), 32u},
    {"offsetof.ciuki_pccard_socket.vcc", __builtin_offsetof(struct ciuki_pccard_socket, vcc), 36u},
    {"offsetof.ciuki_pccard_socket.vpp", __builtin_offsetof(struct ciuki_pccard_socket, vpp), 40u},
    {"offsetof.ciuki_pccard_socket.card_bus", __builtin_offsetof(struct ciuki_pccard_socket, card_bus), 44u},
    {"offsetof.ciuki_pccard_socket.function_count", __builtin_offsetof(struct ciuki_pccard_socket, function_count), 48u},
    {"offsetof.ciuki_pccard_socket.insertions", __builtin_offsetof(struct ciuki_pccard_socket, insertions), 52u},
    {"offsetof.ciuki_pccard_socket.surprises", __builtin_offsetof(struct ciuki_pccard_socket, surprises), 56u},
    {"offsetof.ciuki_pccard_socket.controller", __builtin_offsetof(struct ciuki_pccard_socket, controller), 60u},
    {"offsetof.ciuki_pccard_socket.functions", __builtin_offsetof(struct ciuki_pccard_socket, functions), 92u},
    {"sizeof.ciuki_pccard_info", sizeof(struct ciuki_pccard_info), 3084u},
    {"alignof.ciuki_pccard_info", _Alignof(struct ciuki_pccard_info), 4u},
    {"offsetof.ciuki_pccard_info.version", __builtin_offsetof(struct ciuki_pccard_info, version), 0u},
    {"offsetof.ciuki_pccard_info.size", __builtin_offsetof(struct ciuki_pccard_info, size), 4u},
    {"offsetof.ciuki_pccard_info.generation", __builtin_offsetof(struct ciuki_pccard_info, generation), 8u},
    {"offsetof.ciuki_pccard_info.socket_count", __builtin_offsetof(struct ciuki_pccard_info, socket_count), 12u},
    {"offsetof.ciuki_pccard_info.flags", __builtin_offsetof(struct ciuki_pccard_info, flags), 16u},
    {"offsetof.ciuki_pccard_info.sockets", __builtin_offsetof(struct ciuki_pccard_info, sockets), 20u},
    {"offsetof.ciuki_pccard_info.memory_start", __builtin_offsetof(struct ciuki_pccard_info, memory_start), 3076u},
    {"offsetof.ciuki_pccard_info.memory_end", __builtin_offsetof(struct ciuki_pccard_info, memory_end), 3080u},
    {"sizeof.ciuki_pccard_control", sizeof(struct ciuki_pccard_control), 3108u},
    {"alignof.ciuki_pccard_control", _Alignof(struct ciuki_pccard_control), 4u},
    {"offsetof.ciuki_pccard_control.version", __builtin_offsetof(struct ciuki_pccard_control, version), 0u},
    {"offsetof.ciuki_pccard_control.size", __builtin_offsetof(struct ciuki_pccard_control, size), 4u},
    {"offsetof.ciuki_pccard_control.operation", __builtin_offsetof(struct ciuki_pccard_control, operation), 8u},
    {"offsetof.ciuki_pccard_control.socket", __builtin_offsetof(struct ciuki_pccard_control, socket), 12u},
    {"offsetof.ciuki_pccard_control.result", __builtin_offsetof(struct ciuki_pccard_control, result), 16u},
    {"offsetof.ciuki_pccard_control.reserved", __builtin_offsetof(struct ciuki_pccard_control, reserved), 20u},
    {"offsetof.ciuki_pccard_control.info", __builtin_offsetof(struct ciuki_pccard_control, info), 24u},
    {"sizeof.ciuki_driver_control", sizeof(struct ciuki_driver_control), 100u},
    {"alignof.ciuki_driver_control", _Alignof(struct ciuki_driver_control), 4u},
    {"offsetof.ciuki_driver_control.version", __builtin_offsetof(struct ciuki_driver_control, version), 0u},
    {"offsetof.ciuki_driver_control.size", __builtin_offsetof(struct ciuki_driver_control, size), 4u},
    {"offsetof.ciuki_driver_control.action", __builtin_offsetof(struct ciuki_driver_control, action), 8u},
    {"offsetof.ciuki_driver_control.device_id", __builtin_offsetof(struct ciuki_driver_control, device_id), 12u},
    {"offsetof.ciuki_driver_control.name", __builtin_offsetof(struct ciuki_driver_control, name), 16u},
    {"offsetof.ciuki_driver_control.wait_ms", __builtin_offsetof(struct ciuki_driver_control, wait_ms), 32u},
    {"offsetof.ciuki_driver_control.request_id", __builtin_offsetof(struct ciuki_driver_control, request_id), 36u},
    {"offsetof.ciuki_driver_control.status", __builtin_offsetof(struct ciuki_driver_control, status), 40u},
    {"offsetof.ciuki_driver_control.result", __builtin_offsetof(struct ciuki_driver_control, result), 44u},
    {"offsetof.ciuki_driver_control.step", __builtin_offsetof(struct ciuki_driver_control, step), 48u},
    {"offsetof.ciuki_driver_control.reason", __builtin_offsetof(struct ciuki_driver_control, reason), 52u},
    /* fx-ndis round 34: call 109 and every copied non-PCI field. */
    {"constant.CIUKI_SYS_ISA_DEVICE", (uint32_t)(CIUKI_SYS_ISA_DEVICE), 109u},
    {"constant.CIUKI_ISA_RESOURCES_VERSION", CIUKI_ISA_RESOURCES_VERSION, 1u},
    {"constant.CIUKI_ISA_RES_STATE", CIUKI_ISA_RES_STATE, 1u},
    {"constant.CIUKI_ISA_RES_CONFIG", CIUKI_ISA_RES_CONFIG, 2u},
    {"constant.CIUKI_ISA_RES_VALUE", CIUKI_ISA_RES_VALUE, 3u},
    {"constant.CIUKI_ISA_RES_SAVE", CIUKI_ISA_RES_SAVE, 4u},
    {"constant.CIUKI_ISA_RES_AUTOMATIC", CIUKI_ISA_RES_AUTOMATIC, 5u},
    {"constant.CIUKI_ISA_RES_CURRENT", CIUKI_ISA_RES_CURRENT, 6u},
    {"constant.CIUKI_ISA_RES_FORCED", CIUKI_ISA_RES_FORCED, 1u},
    {"constant.CIUKI_ISA_RES_RESTART", CIUKI_ISA_RES_RESTART, 2u},
    {"constant.CIUKI_ISA_RES_MEM", CIUKI_ISA_RES_MEM, 1u},
    {"constant.CIUKI_ISA_RES_IO", CIUKI_ISA_RES_IO, 2u},
    {"constant.CIUKI_ISA_RES_DMA", CIUKI_ISA_RES_DMA, 3u},
    {"constant.CIUKI_ISA_RES_IRQ", CIUKI_ISA_RES_IRQ, 4u},
    {"sizeof.ciuki_isa_resource_item", sizeof(struct ciuki_isa_resource_item), 16u},
    {"alignof.ciuki_isa_resource_item", _Alignof(struct ciuki_isa_resource_item), 4u},
    {"offsetof.ciuki_isa_resource_item.type", __builtin_offsetof(struct ciuki_isa_resource_item, type), 0u},
    {"offsetof.ciuki_isa_resource_item.flags", __builtin_offsetof(struct ciuki_isa_resource_item, flags), 4u},
    {"offsetof.ciuki_isa_resource_item.start", __builtin_offsetof(struct ciuki_isa_resource_item, start), 8u},
    {"offsetof.ciuki_isa_resource_item.length", __builtin_offsetof(struct ciuki_isa_resource_item, length), 12u},
    {"sizeof.ciuki_isa_resources", sizeof(struct ciuki_isa_resources), 484u},
    {"alignof.ciuki_isa_resources", _Alignof(struct ciuki_isa_resources), 4u},
    {"offsetof.ciuki_isa_resources.version", __builtin_offsetof(struct ciuki_isa_resources, version), 0u},
    {"offsetof.ciuki_isa_resources.size", __builtin_offsetof(struct ciuki_isa_resources, size), 4u},
    {"offsetof.ciuki_isa_resources.action", __builtin_offsetof(struct ciuki_isa_resources, action), 8u},
    {"offsetof.ciuki_isa_resources.index", __builtin_offsetof(struct ciuki_isa_resources, index), 12u},
    {"offsetof.ciuki_isa_resources.key", __builtin_offsetof(struct ciuki_isa_resources, key), 16u},
    {"offsetof.ciuki_isa_resources.config", __builtin_offsetof(struct ciuki_isa_resources, config), 48u},
    {"offsetof.ciuki_isa_resources.configs", __builtin_offsetof(struct ciuki_isa_resources, configs), 52u},
    {"offsetof.ciuki_isa_resources.entry", __builtin_offsetof(struct ciuki_isa_resources, entry), 56u},
    {"offsetof.ciuki_isa_resources.entries", __builtin_offsetof(struct ciuki_isa_resources, entries), 60u},
    {"offsetof.ciuki_isa_resources.priority", __builtin_offsetof(struct ciuki_isa_resources, priority), 64u},
    {"offsetof.ciuki_isa_resources.cursor", __builtin_offsetof(struct ciuki_isa_resources, cursor), 68u},
    {"offsetof.ciuki_isa_resources.next", __builtin_offsetof(struct ciuki_isa_resources, next), 72u},
    {"offsetof.ciuki_isa_resources.start", __builtin_offsetof(struct ciuki_isa_resources, start), 76u},
    {"offsetof.ciuki_isa_resources.length", __builtin_offsetof(struct ciuki_isa_resources, length), 80u},
    {"offsetof.ciuki_isa_resources.conflict", __builtin_offsetof(struct ciuki_isa_resources, conflict), 84u},
    {"offsetof.ciuki_isa_resources.flags", __builtin_offsetof(struct ciuki_isa_resources, flags), 88u},
    {"offsetof.ciuki_isa_resources.count", __builtin_offsetof(struct ciuki_isa_resources, count), 92u},
    {"offsetof.ciuki_isa_resources.problem", __builtin_offsetof(struct ciuki_isa_resources, problem), 96u},
    {"offsetof.ciuki_isa_resources.item", __builtin_offsetof(struct ciuki_isa_resources, item), 100u},
    {"constant.CIUKI_ISA_DEVICE_VERSION", (uint32_t)(CIUKI_ISA_DEVICE_VERSION), 1u},
    {"constant.CIUKI_ISA_DEVICE_RESOURCES", (uint32_t)(CIUKI_ISA_DEVICE_RESOURCES), 24u},
    {"constant.CIUKI_ISA_DEVICE_ALLOCATED", (uint32_t)(CIUKI_ISA_DEVICE_ALLOCATED), 1u},
    {"constant.CIUKI_ISA_DEVICE_RUNNING", (uint32_t)(CIUKI_ISA_DEVICE_RUNNING), 2u},
    {"constant.CIUKI_ISA_DEVICE_BASE", (uint32_t)(CIUKI_ISA_DEVICE_BASE), 524288u},
    {"constant.CIUKI_ISA_ORIGIN_PNP", (uint32_t)(CIUKI_ISA_ORIGIN_PNP), 1u},
    {"constant.CIUKI_ISA_ORIGIN_ACPI", (uint32_t)(CIUKI_ISA_ORIGIN_ACPI), 2u},
    {"constant.CIUKI_ISA_ORIGIN_BIOS", (uint32_t)(CIUKI_ISA_ORIGIN_BIOS), 3u},
    {"constant.CIUKI_ISA_ORIGIN_ROOT", (uint32_t)(CIUKI_ISA_ORIGIN_ROOT), 4u},
    {"constant.CIUKI_ISA_ORIGIN_PCCARD", (uint32_t)(CIUKI_ISA_ORIGIN_PCCARD), 5u},
    {"sizeof.ciuki_isa_device", sizeof(struct ciuki_isa_device), 1600u},
    {"alignof.ciuki_isa_device", _Alignof(struct ciuki_isa_device), 4u},
    {"offsetof.ciuki_isa_device.version", __builtin_offsetof(struct ciuki_isa_device, version), 0u},
    {"offsetof.ciuki_isa_device.size", __builtin_offsetof(struct ciuki_isa_device, size), 4u},
    {"offsetof.ciuki_isa_device.index", __builtin_offsetof(struct ciuki_isa_device, index), 8u},
    {"offsetof.ciuki_isa_device.total", __builtin_offsetof(struct ciuki_isa_device, total), 12u},
    {"offsetof.ciuki_isa_device.origin", __builtin_offsetof(struct ciuki_isa_device, origin), 16u},
    {"offsetof.ciuki_isa_device.problem", __builtin_offsetof(struct ciuki_isa_device, problem), 20u},
    {"offsetof.ciuki_isa_device.resource_count", __builtin_offsetof(struct ciuki_isa_device, resource_count), 24u},
    {"offsetof.ciuki_isa_device.flags", __builtin_offsetof(struct ciuki_isa_device, flags), 28u},
    {"offsetof.ciuki_isa_device.device_id", __builtin_offsetof(struct ciuki_isa_device, device_id), 32u},
    {"offsetof.ciuki_isa_device.instance", __builtin_offsetof(struct ciuki_isa_device, instance), 96u},
    {"offsetof.ciuki_isa_device.hardware_ids", __builtin_offsetof(struct ciuki_isa_device, hardware_ids), 120u},
    {"offsetof.ciuki_isa_device.compatible_ids", __builtin_offsetof(struct ciuki_isa_device, compatible_ids), 320u},
    {"offsetof.ciuki_isa_device.device", __builtin_offsetof(struct ciuki_isa_device, device), 520u},
    {"offsetof.ciuki_isa_device.resources", __builtin_offsetof(struct ciuki_isa_device, resources), 1024u},
    /* fx-ndis round 31 (lead decision 4): call 110 (108 before the final-round merge; 108 is CIUKI_SYS_BLOCK_JOB on main), NdisMRegisterDevice control devices. */
    {"constant.CIUKI_SYS_NDIS_DEVICE", (uint32_t)(CIUKI_SYS_NDIS_DEVICE), 110u},
    {"constant.CIUKI_NDIS_DEVICE_VERSION", (uint32_t)(CIUKI_NDIS_DEVICE_VERSION), 2u},
    {"constant.CIUKI_NDIS_DEVICE_VERSION1", (uint32_t)(CIUKI_NDIS_DEVICE_VERSION1), 1u},
    {"constant.CIUKI_NDIS_DEVICE_SIZE1", (uint32_t)(CIUKI_NDIS_DEVICE_SIZE1), 120u},
    {"constant.CIUKI_NDIS_DEVICE_OPEN", (uint32_t)(CIUKI_NDIS_DEVICE_OPEN), 1u},
    {"constant.CIUKI_NDIS_DEVICE_IOCTL", (uint32_t)(CIUKI_NDIS_DEVICE_IOCTL), 2u},
    {"constant.CIUKI_NDIS_DEVICE_CLOSE", (uint32_t)(CIUKI_NDIS_DEVICE_CLOSE), 3u},
    {"constant.CIUKI_NDIS_DEVICE_WAIT", (uint32_t)(CIUKI_NDIS_DEVICE_WAIT), 4u},
    {"constant.CIUKI_NDIS_DEVICE_CANCEL", (uint32_t)(CIUKI_NDIS_DEVICE_CANCEL), 5u},
    {"constant.CIUKI_NDIS_DEVICE_CANCEL_SYNC", (uint32_t)(CIUKI_NDIS_DEVICE_CANCEL_SYNC), 6u},
    {"constant.CIUKI_NDIS_DEVICE_OVERLAPPED", (uint32_t)(CIUKI_NDIS_DEVICE_OVERLAPPED), 1u},
    {"constant.CIUKI_NDIS_DEVICE_CANCEL_THREAD", (uint32_t)(CIUKI_NDIS_DEVICE_CANCEL_THREAD), 2u},
    {"constant.CIUKI_NDIS_DEVICE_NAME", (uint32_t)(CIUKI_NDIS_DEVICE_NAME), 64u},
    {"constant.CIUKI_NDIS_DEVICE_BUFFER_MAX", (uint32_t)(CIUKI_NDIS_DEVICE_BUFFER_MAX), 65536u},
    {"constant.CIUKI_NDIS_DEVICE_WAIT_MS", (uint32_t)(CIUKI_NDIS_DEVICE_WAIT_MS), 2000u},
    {"sizeof.ciuki_ndis_device", sizeof(struct ciuki_ndis_device), 136u},
    {"alignof.ciuki_ndis_device", _Alignof(struct ciuki_ndis_device), 4u},
    {"offsetof.ciuki_ndis_device.version", __builtin_offsetof(struct ciuki_ndis_device, version), 0u},
    {"offsetof.ciuki_ndis_device.size", __builtin_offsetof(struct ciuki_ndis_device, size), 4u},
    {"offsetof.ciuki_ndis_device.operation", __builtin_offsetof(struct ciuki_ndis_device, operation), 8u},
    {"offsetof.ciuki_ndis_device.handle", __builtin_offsetof(struct ciuki_ndis_device, handle), 12u},
    {"offsetof.ciuki_ndis_device.name", __builtin_offsetof(struct ciuki_ndis_device, name), 16u},
    {"offsetof.ciuki_ndis_device.access", __builtin_offsetof(struct ciuki_ndis_device, access), 80u},
    {"offsetof.ciuki_ndis_device.share", __builtin_offsetof(struct ciuki_ndis_device, share), 84u},
    {"offsetof.ciuki_ndis_device.code", __builtin_offsetof(struct ciuki_ndis_device, code), 88u},
    {"offsetof.ciuki_ndis_device.input", __builtin_offsetof(struct ciuki_ndis_device, input), 92u},
    {"offsetof.ciuki_ndis_device.input_bytes", __builtin_offsetof(struct ciuki_ndis_device, input_bytes), 96u},
    {"offsetof.ciuki_ndis_device.output", __builtin_offsetof(struct ciuki_ndis_device, output), 100u},
    {"offsetof.ciuki_ndis_device.output_bytes", __builtin_offsetof(struct ciuki_ndis_device, output_bytes), 104u},
    {"offsetof.ciuki_ndis_device.status", __builtin_offsetof(struct ciuki_ndis_device, status), 108u},
    {"offsetof.ciuki_ndis_device.information", __builtin_offsetof(struct ciuki_ndis_device, information), 112u},
    {"offsetof.ciuki_ndis_device.output_written", __builtin_offsetof(struct ciuki_ndis_device, output_written), 116u},
    {"offsetof.ciuki_ndis_device.flags", __builtin_offsetof(struct ciuki_ndis_device, flags), 120u},
    {"offsetof.ciuki_ndis_device.request", __builtin_offsetof(struct ciuki_ndis_device, request), 124u},
    {"offsetof.ciuki_ndis_device.thread", __builtin_offsetof(struct ciuki_ndis_device, thread), 128u},
    {"offsetof.ciuki_ndis_device.reserved", __builtin_offsetof(struct ciuki_ndis_device, reserved), 132u},
    /* fx-ndis round 27: bus children, a size-dispatched query of call 76. */
    {"constant.CIUKI_DEVICE_CHILDREN_VERSION", (uint32_t)(CIUKI_DEVICE_CHILDREN_VERSION), 1u},
    {"constant.CIUKI_DEVICE_CHILDREN_MAX", (uint32_t)(CIUKI_DEVICE_CHILDREN_MAX), 4u},
    {"constant.CIUKI_DEVICE_CHILDREN_BUS", (uint32_t)(CIUKI_DEVICE_CHILDREN_BUS), 1u},
    {"constant.CIUKI_DEVICE_CHILDREN_RUNNING", (uint32_t)(CIUKI_DEVICE_CHILDREN_RUNNING), 2u},
    {"constant.CIUKI_BUS_CHILD_DRIVER", (uint32_t)(CIUKI_BUS_CHILD_DRIVER), 1u},
    {"constant.CIUKI_BUS_CHILD_HIDDEN", (uint32_t)(CIUKI_BUS_CHILD_HIDDEN), 2u},
    {"constant.CIUKI_BUS_CHILD_NOT_DISABLEABLE", (uint32_t)(CIUKI_BUS_CHILD_NOT_DISABLEABLE), 4u},
    {"constant.CIUKI_BUS_CHILD_REMOVED", (uint32_t)(CIUKI_BUS_CHILD_REMOVED), 8u},
    {"constant.CIUKI_BUS_CHILD_BUS", (uint32_t)(CIUKI_BUS_CHILD_BUS), 16u},
    {"sizeof.ciuki_bus_child", sizeof(struct ciuki_bus_child), 1912u},
    {"alignof.ciuki_bus_child", _Alignof(struct ciuki_bus_child), 4u},
    {"offsetof.ciuki_bus_child.index", __builtin_offsetof(struct ciuki_bus_child, index), 0u},
    {"offsetof.ciuki_bus_child.problem", __builtin_offsetof(struct ciuki_bus_child, problem), 4u},
    {"offsetof.ciuki_bus_child.started", __builtin_offsetof(struct ciuki_bus_child, started), 8u},
    {"offsetof.ciuki_bus_child.flags", __builtin_offsetof(struct ciuki_bus_child, flags), 12u},
    {"offsetof.ciuki_bus_child.capabilities", __builtin_offsetof(struct ciuki_bus_child, capabilities), 16u},
    {"offsetof.ciuki_bus_child.device_state", __builtin_offsetof(struct ciuki_bus_child, device_state), 20u},
    {"offsetof.ciuki_bus_child.device_id", __builtin_offsetof(struct ciuki_bus_child, device_id), 24u},
    {"offsetof.ciuki_bus_child.instance_id", __builtin_offsetof(struct ciuki_bus_child, instance_id), 224u},
    {"offsetof.ciuki_bus_child.hardware_ids", __builtin_offsetof(struct ciuki_bus_child, hardware_ids), 424u},
    {"offsetof.ciuki_bus_child.compatible_ids", __builtin_offsetof(struct ciuki_bus_child, compatible_ids), 936u},
    {"offsetof.ciuki_bus_child.description", __builtin_offsetof(struct ciuki_bus_child, description), 1448u},
    {"offsetof.ciuki_bus_child.location", __builtin_offsetof(struct ciuki_bus_child, location), 1576u},
    {"offsetof.ciuki_bus_child.driver_name", __builtin_offsetof(struct ciuki_bus_child, driver_name), 1704u},
    {"offsetof.ciuki_bus_child.service", __builtin_offsetof(struct ciuki_bus_child, service), 1832u},
    {"offsetof.ciuki_bus_child.reason", __builtin_offsetof(struct ciuki_bus_child, reason), 1864u},
    {"sizeof.ciuki_device_children", sizeof(struct ciuki_device_children), 7920u},
    {"alignof.ciuki_device_children", _Alignof(struct ciuki_device_children), 4u},
    {"offsetof.ciuki_device_children.version", __builtin_offsetof(struct ciuki_device_children, version), 0u},
    {"offsetof.ciuki_device_children.size", __builtin_offsetof(struct ciuki_device_children, size), 4u},
    {"offsetof.ciuki_device_children.bus", __builtin_offsetof(struct ciuki_device_children, bus), 8u},
    {"offsetof.ciuki_device_children.slot", __builtin_offsetof(struct ciuki_device_children, slot), 12u},
    {"offsetof.ciuki_device_children.function", __builtin_offsetof(struct ciuki_device_children, function), 16u},
    {"offsetof.ciuki_device_children.count", __builtin_offsetof(struct ciuki_device_children, count), 20u},
    {"offsetof.ciuki_device_children.flags", __builtin_offsetof(struct ciuki_device_children, flags), 24u},
    {"offsetof.ciuki_device_children.problem", __builtin_offsetof(struct ciuki_device_children, problem), 28u},
    {"offsetof.ciuki_device_children.bus_name", __builtin_offsetof(struct ciuki_device_children, bus_name), 32u},
    {"offsetof.ciuki_device_children.bus_service", __builtin_offsetof(struct ciuki_device_children, bus_service), 160u},
    {"offsetof.ciuki_device_children.reason", __builtin_offsetof(struct ciuki_device_children, reason), 192u},
    {"offsetof.ciuki_device_children.children", __builtin_offsetof(struct ciuki_device_children, children), 272u},
    {"constant.CIUKI_DEVICE_CHILDREN_PAGE_VERSION", (uint32_t)(CIUKI_DEVICE_CHILDREN_PAGE_VERSION), 2u},
    {"constant.CIUKI_DEVICE_CHILDREN_PAGE", (uint32_t)(CIUKI_DEVICE_CHILDREN_PAGE), 4u},
    {"constant.CIUKI_BUS_CHILD_ROOT", (uint32_t)(CIUKI_BUS_CHILD_ROOT), 0xffffffffu},
    {"sizeof.ciuki_device_children_page", sizeof(struct ciuki_device_children_page), 7960u},
    {"alignof.ciuki_device_children_page", _Alignof(struct ciuki_device_children_page), 4u},
    {"offsetof.ciuki_device_children_page.version", __builtin_offsetof(struct ciuki_device_children_page, version), 0u},
    {"offsetof.ciuki_device_children_page.size", __builtin_offsetof(struct ciuki_device_children_page, size), 4u},
    {"offsetof.ciuki_device_children_page.bus", __builtin_offsetof(struct ciuki_device_children_page, bus), 8u},
    {"offsetof.ciuki_device_children_page.slot", __builtin_offsetof(struct ciuki_device_children_page, slot), 12u},
    {"offsetof.ciuki_device_children_page.function", __builtin_offsetof(struct ciuki_device_children_page, function), 16u},
    {"offsetof.ciuki_device_children_page.first", __builtin_offsetof(struct ciuki_device_children_page, first), 20u},
    {"offsetof.ciuki_device_children_page.total", __builtin_offsetof(struct ciuki_device_children_page, total), 24u},
    {"offsetof.ciuki_device_children_page.count", __builtin_offsetof(struct ciuki_device_children_page, count), 28u},
    {"offsetof.ciuki_device_children_page.flags", __builtin_offsetof(struct ciuki_device_children_page, flags), 32u},
    {"offsetof.ciuki_device_children_page.problem", __builtin_offsetof(struct ciuki_device_children_page, problem), 36u},
    {"offsetof.ciuki_device_children_page.bus_name", __builtin_offsetof(struct ciuki_device_children_page, bus_name), 40u},
    {"offsetof.ciuki_device_children_page.bus_service", __builtin_offsetof(struct ciuki_device_children_page, bus_service), 168u},
    {"offsetof.ciuki_device_children_page.reason", __builtin_offsetof(struct ciuki_device_children_page, reason), 200u},
    {"offsetof.ciuki_device_children_page.children", __builtin_offsetof(struct ciuki_device_children_page, children), 280u},
    {"offsetof.ciuki_device_children_page.parent", __builtin_offsetof(struct ciuki_device_children_page, parent), 7928u},
    {"offsetof.ciuki_device_children_page.reported", __builtin_offsetof(struct ciuki_device_children_page, reported), 7944u},
    {"constant.CIUKI_SYS_DEVCTL", (uint32_t)(CIUKI_SYS_DEVCTL), 69u},
    /* f3-02: DOS window VM record (execution-abi.md, F3-02 amendment). */
    {"constant.CIUKI_SYS_DOSVM", (uint32_t)(CIUKI_SYS_DOSVM), 72u},
    /* Power control (execution-abi.md, amendment 2026-10-12). */
    {"constant.CIUKI_SYS_POWER", (uint32_t)(CIUKI_SYS_POWER), 73u},
    {"constant.CIUKI_SYS_LAUNCH_MARK", (uint32_t)(CIUKI_SYS_LAUNCH_MARK), 75u},
    {"constant.CIUKI_LAUNCH_STATUS", CIUKI_LAUNCH_STATUS, 0u},
    {"constant.CIUKI_LAUNCH_BEGIN", CIUKI_LAUNCH_BEGIN, 1u},
    {"constant.CIUKI_LAUNCH_CONFIGURE", CIUKI_LAUNCH_CONFIGURE, 2u},
    {"constant.CIUKI_LAUNCH_DAMAGE", CIUKI_LAUNCH_DAMAGE, 3u},
    {"constant.CIUKI_LAUNCH_FRAME", CIUKI_LAUNCH_FRAME, 4u},
    {"constant.CIUKI_POWER_REBOOT", (uint32_t)(CIUKI_POWER_REBOOT), 1u},
    {"constant.CIUKI_POWER_OFF", (uint32_t)(CIUKI_POWER_OFF), 2u},
    {"constant.CIUKI_POWER_QUERY", (uint32_t)(CIUKI_POWER_QUERY), 3u},
    {"constant.CIUKI_POWER_CAN_REBOOT", (uint32_t)(CIUKI_POWER_CAN_REBOOT), 1u},
    {"constant.CIUKI_POWER_CAN_OFF", (uint32_t)(CIUKI_POWER_CAN_OFF), 2u},
    {"constant.CIUKI_POWER_STOPPED", CIUKI_POWER_STOPPED, 4u},
    {"constant.CIUKI_POWER_UNCERTAIN", CIUKI_POWER_UNCERTAIN, 8u},
    {"constant.CIUKI_POWER_REFUSED_SHIFT", CIUKI_POWER_REFUSED_SHIFT, 8u},
    {"constant.CIUKI_POWER_REFUSED_MASK", CIUKI_POWER_REFUSED_MASK, 65280u},
    {"constant.CIUKI_POWER_INSTANCE_SHIFT", CIUKI_POWER_INSTANCE_SHIFT, 16u},
    {"constant.CIUKI_POWER_INSTANCE_MASK", CIUKI_POWER_INSTANCE_MASK, 16711680u},
    {"constant.CIUKI_POWER_COMPONENT_NONE", CIUKI_POWER_COMPONENT_NONE, 0u},
    {"constant.CIUKI_POWER_COMPONENT_STORAGE", CIUKI_POWER_COMPONENT_STORAGE, 1u},
    {"constant.CIUKI_POWER_COMPONENT_NETWORK", CIUKI_POWER_COMPONENT_NETWORK, 2u},
    {"constant.CIUKI_POWER_COMPONENT_AUDIO", CIUKI_POWER_COMPONENT_AUDIO, 3u},
    {"constant.CIUKI_POWER_COMPONENT_USB", CIUKI_POWER_COMPONENT_USB, 4u},
    {"constant.CIUKI_POWER_COMPONENT_DISK", CIUKI_POWER_COMPONENT_DISK, 5u},
    {"constant.CIUKI_POWER_COMPONENT_PROVIDER", CIUKI_POWER_COMPONENT_PROVIDER, 6u},
    {"constant.CIUKI_DOSVM_VERSION", (uint32_t)(CIUKI_DOSVM_VERSION), 1u},
    {"constant.CIUKI_DOSVM_CIUKIDOS", CIUKI_DOSVM_CIUKIDOS, 0u},
    {"constant.CIUKI_DOSVM_FREEDOS13", CIUKI_DOSVM_FREEDOS13, 1u},
    {"constant.CIUKI_DOSVM_UNIFIED", CIUKI_DOSVM_UNIFIED, 2u},
    {"constant.CIUKI_DOSVM_GAME_COUNT", CIUKI_DOSVM_GAME_COUNT, 5u},
    {"constant.CIUKI_DOSVM_MEMORY_PAGED", CIUKI_DOSVM_MEMORY_PAGED, 0u},
    {"constant.CIUKI_DOSVM_MEMORY_LOCKED", CIUKI_DOSVM_MEMORY_LOCKED, 1u},
    {"constant.CIUKI_DOSVM_CPU_DISABLE_VME", CIUKI_DOSVM_CPU_DISABLE_VME, 1u},
    {"constant.CIUKI_DOSVM_WIDTH", (uint32_t)(CIUKI_DOSVM_WIDTH), 640u},
    {"constant.CIUKI_DOSVM_HEIGHT", (uint32_t)(CIUKI_DOSVM_HEIGHT), 480u},
    {"constant.CIUKI_DOSVM_NAME_MAX", (uint32_t)(CIUKI_DOSVM_NAME_MAX), 31u},
    {"constant.CIUKI_DOSVM_CREATE", (uint32_t)(CIUKI_DOSVM_CREATE), 1u},
    {"constant.CIUKI_DOSVM_PRESENT", (uint32_t)(CIUKI_DOSVM_PRESENT), 2u},
    {"constant.CIUKI_DOSVM_INPUT", (uint32_t)(CIUKI_DOSVM_INPUT), 3u},
    {"constant.CIUKI_DOSVM_FOCUS", (uint32_t)(CIUKI_DOSVM_FOCUS), 4u},
    {"constant.CIUKI_DOSVM_CLOSE", (uint32_t)(CIUKI_DOSVM_CLOSE), 5u},
    {"constant.CIUKI_DOSVM_STATUS", (uint32_t)(CIUKI_DOSVM_STATUS), 6u},
    {"constant.CIUKI_DOSVM_LAUNCH", (uint32_t)(CIUKI_DOSVM_LAUNCH), 7u},
    {"constant.CIUKI_DOSVM_PRESENT_BANDS", (uint32_t)(CIUKI_DOSVM_PRESENT_BANDS), 8u},
    {"constant.CIUKI_DOSVM_PRESENT_SCANLINES", (uint32_t)(CIUKI_DOSVM_PRESENT_SCANLINES), 1u},
    {"constant.CIUKI_DOSVM_FULLSCREEN", (uint32_t)(CIUKI_DOSVM_FULLSCREEN), 9u},
    {"constant.CIUKI_DOSVM_BACKGROUND", (uint32_t)(CIUKI_DOSVM_BACKGROUND), 10u},
    {"constant.CIUKI_DOSVM_TEXT", CIUKI_DOSVM_TEXT, 18u},
    {"constant.CIUKI_DOSVM_MARK", CIUKI_DOSVM_MARK, 19u},
    {"constant.CIUKI_DOSVM_TEXT_MAX", CIUKI_DOSVM_TEXT_MAX, 16000u},
    {"constant.CIUKI_DOSVM_WAIT_PRESENT", CIUKI_DOSVM_WAIT_PRESENT, 11u},
    {"constant.CIUKI_DOSVM_GAME_QUERY", CIUKI_DOSVM_GAME_QUERY, 12u},
    {"constant.CIUKI_DOSVM_GAME_REMOVE", CIUKI_DOSVM_GAME_REMOVE, 13u},
    {"constant.CIUKI_DOSVM_SAVE_QUERY", CIUKI_DOSVM_SAVE_QUERY, 14u},
    {"constant.CIUKI_DOSVM_SAVE_RESET", CIUKI_DOSVM_SAVE_RESET, 15u},
    {"constant.CIUKI_DOSVM_SAVE_EXPORT", CIUKI_DOSVM_SAVE_EXPORT, 16u},
    {"constant.CIUKI_DOSVM_SAVE_MIGRATE", CIUKI_DOSVM_SAVE_MIGRATE, 29u},
    {"constant.CIUKI_DOSVM_SAVE_VERSIONS", CIUKI_DOSVM_SAVE_VERSIONS, 30u},
    {"constant.CIUKI_DOSVM_SAVE_RESTORE", CIUKI_DOSVM_SAVE_RESTORE, 31u},
    {"sizeof.ciuki_dosvm_save_version", sizeof(struct ciuki_dosvm_save_version), 156u},
    {"alignof.ciuki_dosvm_save_version", _Alignof(struct ciuki_dosvm_save_version), 4u},
    {"offsetof.ciuki_dosvm_save_version.version", __builtin_offsetof(struct ciuki_dosvm_save_version, version), 0u},
    {"offsetof.ciuki_dosvm_save_version.size", __builtin_offsetof(struct ciuki_dosvm_save_version, size), 4u},
    {"offsetof.ciuki_dosvm_save_version.game", __builtin_offsetof(struct ciuki_dosvm_save_version, game), 8u},
    {"offsetof.ciuki_dosvm_save_version.cursor", __builtin_offsetof(struct ciuki_dosvm_save_version, cursor), 12u},
    {"offsetof.ciuki_dosvm_save_version.bytes", __builtin_offsetof(struct ciuki_dosvm_save_version, bytes), 16u},
    {"offsetof.ciuki_dosvm_save_version.write_date", __builtin_offsetof(struct ciuki_dosvm_save_version, write_date), 20u},
    {"offsetof.ciuki_dosvm_save_version.write_time", __builtin_offsetof(struct ciuki_dosvm_save_version, write_time), 22u},
    {"offsetof.ciuki_dosvm_save_version.base", __builtin_offsetof(struct ciuki_dosvm_save_version, base), 24u},
    {"offsetof.ciuki_dosvm_save_version.archive", __builtin_offsetof(struct ciuki_dosvm_save_version, archive), 89u},
    {"offsetof.ciuki_dosvm_save_version.reserved", __builtin_offsetof(struct ciuki_dosvm_save_version, reserved), 153u},
    /* fx-gap61 DOS-9: the private DOS drive in CiukiDOS mode. */
    {"constant.CIUKI_DOSVM_DRIVE_EXPORT", CIUKI_DOSVM_DRIVE_EXPORT, 32u},
    {"constant.CIUKI_DOSVM_DRIVE_ABSORB", CIUKI_DOSVM_DRIVE_ABSORB, 33u},
    {"constant.CIUKI_DOSVM_DRIVE_DISCARD", CIUKI_DOSVM_DRIVE_DISCARD, 1u},
    {"constant.CIUKI_DOSVM_DRIVE_STALE", CIUKI_DOSVM_DRIVE_STALE, 1u},
    {"sizeof.ciuki_dosvm_drive_image", sizeof(struct ciuki_dosvm_drive_image), 64u},
    {"alignof.ciuki_dosvm_drive_image", _Alignof(struct ciuki_dosvm_drive_image), 4u},
    {"offsetof.ciuki_dosvm_drive_image.version", __builtin_offsetof(struct ciuki_dosvm_drive_image, version), 0u},
    {"offsetof.ciuki_dosvm_drive_image.size", __builtin_offsetof(struct ciuki_dosvm_drive_image, size), 4u},
    {"offsetof.ciuki_dosvm_drive_image.game", __builtin_offsetof(struct ciuki_dosvm_drive_image, game), 8u},
    {"offsetof.ciuki_dosvm_drive_image.flags", __builtin_offsetof(struct ciuki_dosvm_drive_image, flags), 12u},
    {"offsetof.ciuki_dosvm_drive_image.header_lba", __builtin_offsetof(struct ciuki_dosvm_drive_image, header_lba), 16u},
    {"offsetof.ciuki_dosvm_drive_image.nonce", __builtin_offsetof(struct ciuki_dosvm_drive_image, nonce), 20u},
    {"offsetof.ciuki_dosvm_drive_image.disk_sectors", __builtin_offsetof(struct ciuki_dosvm_drive_image, disk_sectors), 28u},
    {"offsetof.ciuki_dosvm_drive_image.runs", __builtin_offsetof(struct ciuki_dosvm_drive_image, runs), 32u},
    {"offsetof.ciuki_dosvm_drive_image.changed", __builtin_offsetof(struct ciuki_dosvm_drive_image, changed), 36u},
    {"offsetof.ciuki_dosvm_drive_image.state", __builtin_offsetof(struct ciuki_dosvm_drive_image, state), 40u},
    {"offsetof.ciuki_dosvm_drive_image.reserved", __builtin_offsetof(struct ciuki_dosvm_drive_image, reserved), 44u},
    {"constant.CIUKI_DOSVM_IMAGE_QUERY", CIUKI_DOSVM_IMAGE_QUERY, 17u},
    {"constant.CIUKI_DOSVM_TEXT_CHUNK", CIUKI_DOSVM_TEXT_CHUNK, 22u},
    {"constant.CIUKI_DOSVM_POLICY", CIUKI_DOSVM_POLICY, 23u},
    {"constant.CIUKI_DOSVM_TITLE_LIST", CIUKI_DOSVM_TITLE_LIST, 24u},
    {"constant.CIUKI_DOSVM_TITLE_PAGE_VERSION", CIUKI_DOSVM_TITLE_PAGE_VERSION, 2u},
    {"constant.CIUKI_FILE_INFO_CHECK_REMOVE", CIUKI_FILE_INFO_CHECK_REMOVE, 2u},
    {"constant.CIUKI_DOSVM_TITLE_REMOVE", CIUKI_DOSVM_TITLE_REMOVE, 25u},
    {"constant.CIUKI_DOSVM_TITLE_TEXT_MAX", CIUKI_DOSVM_TITLE_TEXT_MAX, 4096u},
    {"constant.CIUKI_DOSVM_TEXT_BYTES", CIUKI_DOSVM_TEXT_BYTES, 48u},
    {"constant.CIUKI_DOSVM_PROGRAM_RETURNED", CIUKI_DOSVM_PROGRAM_RETURNED, 128u},
    {"constant.CIUKI_DOSVM_GRAPHICS", CIUKI_DOSVM_GRAPHICS, 256u},
    {"constant.CIUKI_DOSVM_FULLSCREEN_HOTKEY", CIUKI_DOSVM_FULLSCREEN_HOTKEY, 512u},
    {"constant.CIUKI_DOSVM_EXIT_VALID", CIUKI_DOSVM_EXIT_VALID, 0x80000000u},
    {"sizeof.ciuki_dosvm_text_chunk", sizeof(struct ciuki_dosvm_text_chunk), 64u},
    {"alignof.ciuki_dosvm_text_chunk", _Alignof(struct ciuki_dosvm_text_chunk), 4u},
    {"offsetof.ciuki_dosvm_text_chunk.row", __builtin_offsetof(struct ciuki_dosvm_text_chunk,row), 0u},
    {"offsetof.ciuki_dosvm_text_chunk.column", __builtin_offsetof(struct ciuki_dosvm_text_chunk,column), 4u},
    {"offsetof.ciuki_dosvm_text_chunk.columns", __builtin_offsetof(struct ciuki_dosvm_text_chunk,columns), 8u},
    {"offsetof.ciuki_dosvm_text_chunk.rows", __builtin_offsetof(struct ciuki_dosvm_text_chunk,rows), 12u},
    {"offsetof.ciuki_dosvm_text_chunk.characters", __builtin_offsetof(struct ciuki_dosvm_text_chunk,characters), 16u},
    {"sizeof.ciuki_dosvm_policy", sizeof(struct ciuki_dosvm_policy), 40u},
    {"alignof.ciuki_dosvm_policy", _Alignof(struct ciuki_dosvm_policy), 4u},
    {"offsetof.ciuki_dosvm_policy.marking", __builtin_offsetof(struct ciuki_dosvm_policy,marking), 0u},
    {"offsetof.ciuki_dosvm_policy.idle_sensitivity", __builtin_offsetof(struct ciuki_dosvm_policy,idle_sensitivity), 4u},
    {"offsetof.ciuki_dosvm_policy.guest_keys", __builtin_offsetof(struct ciuki_dosvm_policy,guest_keys), 8u},
    {"offsetof.ciuki_dosvm_policy.exclusive_foreground", __builtin_offsetof(struct ciuki_dosvm_policy,exclusive_foreground), 12u},
    {"offsetof.ciuki_dosvm_policy.detect_windows", __builtin_offsetof(struct ciuki_dosvm_policy,detect_windows), 16u},
    {"constant.CIUKI_DOSVM_CARET_SYSTEM", CIUKI_DOSVM_CARET_SYSTEM, 1u},
    {"offsetof.ciuki_dosvm_policy.caret_flags", __builtin_offsetof(struct ciuki_dosvm_policy,caret_flags), 20u},
    {"offsetof.ciuki_dosvm_policy.caret_blink_ms", __builtin_offsetof(struct ciuki_dosvm_policy,caret_blink_ms), 24u},
    {"offsetof.ciuki_dosvm_policy.reserved", __builtin_offsetof(struct ciuki_dosvm_policy,reserved), 28u},
    /* fx-pif: Windows shortcut keys a DOS program receives (PIF option bits). */
    {"constant.CIUKI_DOSVM_KEY_ALT_TAB", CIUKI_DOSVM_KEY_ALT_TAB, 0x20u},
    {"constant.CIUKI_DOSVM_KEY_ALT_ESC", CIUKI_DOSVM_KEY_ALT_ESC, 0x40u},
    {"constant.CIUKI_DOSVM_KEY_ALT_SPACE", CIUKI_DOSVM_KEY_ALT_SPACE, 0x80u},
    {"constant.CIUKI_DOSVM_KEY_ALT_ENTER", CIUKI_DOSVM_KEY_ALT_ENTER, 0x100u},
    {"constant.CIUKI_DOSVM_KEY_ALT_PRTSC", CIUKI_DOSVM_KEY_ALT_PRTSC, 0x200u},
    {"constant.CIUKI_DOSVM_KEY_PRTSC", CIUKI_DOSVM_KEY_PRTSC, 0x400u},
    {"constant.CIUKI_DOSVM_KEY_CTRL_ESC", CIUKI_DOSVM_KEY_CTRL_ESC, 0x800u},
    {"constant.CIUKI_DOSVM_KEYS", CIUKI_DOSVM_KEYS, 0xFE0u},
    {"constant.CIUKI_DOSVM_COM_DEFAULT", CIUKI_DOSVM_COM_DEFAULT, 0u},
    {"constant.CIUKI_DOSVM_COM_NULL", CIUKI_DOSVM_COM_NULL, 1u},
    {"constant.CIUKI_DOSVM_COM_DISABLED", CIUKI_DOSVM_COM_DISABLED, 2u},
    {"constant.CIUKI_DOSVM_COM_3F8", CIUKI_DOSVM_COM_3F8, 3u},
    {"constant.CIUKI_DOSVM_COM_2F8", CIUKI_DOSVM_COM_2F8, 4u},
    {"constant.CIUKI_DOSVM_COM_3E8", CIUKI_DOSVM_COM_3E8, 5u},
    {"constant.CIUKI_DOSVM_COM_2E8", CIUKI_DOSVM_COM_2E8, 6u},
    {"constant.CIUKI_DOSVM_COM_SYSTEM_BASE", CIUKI_DOSVM_COM_SYSTEM_BASE, 7u},
    {"constant.CIUKI_DOSVM_COM_MAX", CIUKI_DOSVM_COM_MAX, 14u},
    {"constant.CIUKI_DESKTOP_PLACEMENT_VERSION", CIUKI_DESKTOP_PLACEMENT_VERSION, 1u},
    {"constant.CIUKI_DESKTOP_MINIMIZED", CIUKI_DESKTOP_MINIMIZED, 1u},
    {"constant.CIUKI_DESKTOP_MAXIMIZED", CIUKI_DESKTOP_MAXIMIZED, 2u},
    {"constant.CIUKI_DESKTOP_SHOW_FLAGS", CIUKI_DESKTOP_SHOW_FLAGS, 3u},
    {"constant.CIUKI_SYSTEM_SETTING_DOS_CONFIG", CIUKI_SYSTEM_SETTING_DOS_CONFIG, 7u},
    {"constant.CIUKI_SYSTEM_SETTING_DOS_AUTOEXEC", CIUKI_SYSTEM_SETTING_DOS_AUTOEXEC, 8u},
    {"constant.CIUKI_SYSTEM_SETTING_DOS_BOOT", CIUKI_SYSTEM_SETTING_DOS_BOOT, 9u},
    {"sizeof.ciuki_desktop_placement", sizeof(struct ciuki_desktop_placement), 20u},
    {"alignof.ciuki_desktop_placement", _Alignof(struct ciuki_desktop_placement), 4u},
    {"offsetof.ciuki_desktop_placement.x", __builtin_offsetof(struct ciuki_desktop_placement,x), 0u},
    {"offsetof.ciuki_desktop_placement.y", __builtin_offsetof(struct ciuki_desktop_placement,y), 4u},
    {"offsetof.ciuki_desktop_placement.normal_x", __builtin_offsetof(struct ciuki_desktop_placement,normal_x), 8u},
    {"offsetof.ciuki_desktop_placement.normal_y", __builtin_offsetof(struct ciuki_desktop_placement,normal_y), 12u},
    {"offsetof.ciuki_desktop_placement.show", __builtin_offsetof(struct ciuki_desktop_placement,show), 16u},
    {"sizeof.ciuki_dosvm_boot", sizeof(struct ciuki_dosvm_boot), 8u},
    {"alignof.ciuki_dosvm_boot", _Alignof(struct ciuki_dosvm_boot), 4u},
    {"offsetof.ciuki_dosvm_boot.environment_bytes", __builtin_offsetof(struct ciuki_dosvm_boot,environment_bytes), 0u},
    {"offsetof.ciuki_dosvm_boot.flags", __builtin_offsetof(struct ciuki_dosvm_boot,flags), 4u},
    {"offsetof.ciuki_dosvm_command.boot", __builtin_offsetof(struct ciuki_dosvm_command,boot), 20u},
    {"constant.CIUKI_DOSVM_ENVIRONMENT_MIN", CIUKI_DOSVM_ENVIRONMENT_MIN, 256u},
    {"constant.CIUKI_DOSVM_ENVIRONMENT_MAX", CIUKI_DOSVM_ENVIRONMENT_MAX, 4096u},
    {"constant.CIUKI_DOSVM_BOOT_NO_HMA", CIUKI_DOSVM_BOOT_NO_HMA, 1u},
    {"constant.CIUKI_DOSVM_BOOT_SLOW_VIDEO", CIUKI_DOSVM_BOOT_SLOW_VIDEO, 2u},
    {"constant.CIUKI_DOSVM_BOOT_RETAIN_VIDEO", CIUKI_DOSVM_BOOT_RETAIN_VIDEO, 4u},
    {"constant.CIUKI_DOSVM_BOOT_ITALIAN", CIUKI_DOSVM_BOOT_ITALIAN, 8u},
    {"constant.CIUKI_DOSVM_BOOT_PROTECT", CIUKI_DOSVM_BOOT_PROTECT, 16u},
    {"constant.CIUKI_DOSVM_BOOT_STDIO", CIUKI_DOSVM_BOOT_STDIO, 32u},
    {"constant.CIUKI_DOSVM_BOOT_FLAGS", CIUKI_DOSVM_BOOT_FLAGS, 63u},
    /* fx-pif: CREATE memory limits (PIF Memory page), over the damage words. */
    {"constant.CIUKI_DOSVM_LIMIT_AUTO", CIUKI_DOSVM_LIMIT_AUTO, 0u},
    {"constant.CIUKI_DOSVM_LIMIT_NONE", CIUKI_DOSVM_LIMIT_NONE, 0xFFFFFFFFu},
    {"constant.CIUKI_DOSVM_LIMIT_MAX", CIUKI_DOSVM_LIMIT_MAX, 65535u},
    {"constant.CIUKI_DOSVM_CONVENTIONAL_MIN", CIUKI_DOSVM_CONVENTIONAL_MIN, 160u},
    {"constant.CIUKI_DOSVM_CONVENTIONAL_MAX", CIUKI_DOSVM_CONVENTIONAL_MAX, 640u},
    {"sizeof.ciuki_dosvm_limits", sizeof(struct ciuki_dosvm_limits), 16u},
    {"alignof.ciuki_dosvm_limits", _Alignof(struct ciuki_dosvm_limits), 4u},
    {"offsetof.ciuki_dosvm_limits.conventional_kb", __builtin_offsetof(struct ciuki_dosvm_limits,conventional_kb), 0u},
    {"offsetof.ciuki_dosvm_limits.ems_kb", __builtin_offsetof(struct ciuki_dosvm_limits,ems_kb), 4u},
    {"offsetof.ciuki_dosvm_limits.xms_kb", __builtin_offsetof(struct ciuki_dosvm_limits,xms_kb), 8u},
    {"offsetof.ciuki_dosvm_limits.dpmi_kb", __builtin_offsetof(struct ciuki_dosvm_limits,dpmi_kb), 12u},
    {"constant.CIUKI_DOSVM_IMAGE_UNCHECKED", CIUKI_DOSVM_IMAGE_UNCHECKED, 0u},
    {"constant.CIUKI_DOSVM_IMAGE_VERIFYING", CIUKI_DOSVM_IMAGE_VERIFYING, 1u},
    {"constant.CIUKI_DOSVM_IMAGE_VERIFIED", CIUKI_DOSVM_IMAGE_VERIFIED, 2u},
    {"constant.CIUKI_DOSVM_IMAGE_MISMATCH", CIUKI_DOSVM_IMAGE_MISMATCH, 3u},
    {"constant.CIUKI_DOSVM_IMAGE_FAILED", CIUKI_DOSVM_IMAGE_FAILED, 4u},
    {"constant.CIUKI_DOSVM_SAVE_FULL", CIUKI_DOSVM_SAVE_FULL, 64u},
    {"constant.CIUKI_DOSVM_WAIT_MAX_MS", CIUKI_DOSVM_WAIT_MAX_MS, 50u},
    {"constant.CIUKI_DOSVM_EVENT_VIDEO", CIUKI_DOSVM_EVENT_VIDEO, 1u},
    {"constant.CIUKI_DOSVM_EVENT_STATE", CIUKI_DOSVM_EVENT_STATE, 2u},
    {"constant.CIUKI_DOSVM_EVENT_CONSOLE", CIUKI_DOSVM_EVENT_CONSOLE, 4u},
    {"constant.CIUKI_DOSVM_EVENT_TIMEOUT", CIUKI_DOSVM_EVENT_TIMEOUT, 8u},
    {"constant.CIUKI_DOSVM_FULL_SCREEN", (uint32_t)(CIUKI_DOSVM_FULL_SCREEN), 4u},
    {"constant.CIUKI_DOSVM_SUSPENDED", (uint32_t)(CIUKI_DOSVM_SUSPENDED), 8u},
    {"constant.CIUKI_DOSVM_SHELL_READY", CIUKI_DOSVM_SHELL_READY, 32u},
    {"constant.CIUKI_DOSVM_FULLSCREEN_REFUSED", (uint32_t)(CIUKI_DOSVM_FULLSCREEN_REFUSED), 16u},
    {"constant.CIUKI_DOSVM_VIDEO_READY", (uint32_t)(CIUKI_DOSVM_VIDEO_READY), 1u},
    {"constant.CIUKI_DOSVM_LAUNCH_FAILED", (uint32_t)(CIUKI_DOSVM_LAUNCH_FAILED), 2u},
    {"constant.CIUKI_DOSVM_BOOTING", (uint32_t)(CIUKI_DOSVM_BOOTING), 0u},
    {"constant.CIUKI_DOSVM_RUNNING", (uint32_t)(CIUKI_DOSVM_RUNNING), 1u},
    {"constant.CIUKI_DOSVM_STOPPED", (uint32_t)(CIUKI_DOSVM_STOPPED), 2u},
    {"constant.CIUKI_DOSVM_CLIP_REQUEST", CIUKI_DOSVM_CLIP_REQUEST, 20u},
    {"constant.CIUKI_DOSVM_CLIP_COMPLETE", CIUKI_DOSVM_CLIP_COMPLETE, 21u},
    {"constant.CIUKI_DOSVM_CLIP_MAX", CIUKI_DOSVM_CLIP_MAX, 65536u},
    {"constant.CIUKI_DOSVM_CLIP_SCREEN", CIUKI_DOSVM_CLIP_SCREEN, 256u},
    {"constant.CIUKI_DOSVM_EVENT_CLIPBOARD", CIUKI_DOSVM_EVENT_CLIPBOARD, 16u},
    {"sizeof.ciuki_dosvm_clip", sizeof(struct ciuki_dosvm_clip), 40u},
    {"alignof.ciuki_dosvm_clip", _Alignof(struct ciuki_dosvm_clip), 4u},
    {"offsetof.ciuki_dosvm_clip.serial", __builtin_offsetof(struct ciuki_dosvm_clip,serial), 0u},
    {"offsetof.ciuki_dosvm_clip.op", __builtin_offsetof(struct ciuki_dosvm_clip,op), 4u},
    {"offsetof.ciuki_dosvm_clip.format", __builtin_offsetof(struct ciuki_dosvm_clip,format), 8u},
    {"offsetof.ciuki_dosvm_clip.bytes", __builtin_offsetof(struct ciuki_dosvm_clip,bytes), 12u},
    {"offsetof.ciuki_dosvm_clip.buffer", __builtin_offsetof(struct ciuki_dosvm_clip,buffer), 16u},
    {"offsetof.ciuki_dosvm_clip.capacity", __builtin_offsetof(struct ciuki_dosvm_clip,capacity), 20u},
    {"offsetof.ciuki_dosvm_clip.result", __builtin_offsetof(struct ciuki_dosvm_clip,result), 24u},
    {"offsetof.ciuki_dosvm_clip.reserved", __builtin_offsetof(struct ciuki_dosvm_clip,reserved), 32u},
    {"offsetof.ciuki_dosvm_command.clip", __builtin_offsetof(struct ciuki_dosvm_command,clip), 72u},
    {"sizeof.ciuki_dosvm_text", sizeof(struct ciuki_dosvm_text), 40u},
    {"alignof.ciuki_dosvm_text", _Alignof(struct ciuki_dosvm_text), 4u},
    {"offsetof.ciuki_dosvm_text.buffer", __builtin_offsetof(struct ciuki_dosvm_text,buffer), 0u},
    {"offsetof.ciuki_dosvm_text.capacity", __builtin_offsetof(struct ciuki_dosvm_text,capacity), 4u},
    {"offsetof.ciuki_dosvm_text.columns", __builtin_offsetof(struct ciuki_dosvm_text,columns), 8u},
    {"offsetof.ciuki_dosvm_text.rows", __builtin_offsetof(struct ciuki_dosvm_text,rows), 12u},
    {"offsetof.ciuki_dosvm_text.cell_height", __builtin_offsetof(struct ciuki_dosvm_text,cell_height), 16u},
    {"offsetof.ciuki_dosvm_text.reserved", __builtin_offsetof(struct ciuki_dosvm_text,reserved), 24u},
    {"offsetof.ciuki_dosvm_command.text", __builtin_offsetof(struct ciuki_dosvm_command,text), 72u},
    {"sizeof.ciuki_dosvm_command", sizeof(struct ciuki_dosvm_command), 136u},
    {"alignof.ciuki_dosvm_command", _Alignof(struct ciuki_dosvm_command), 4u},
    {"offsetof.ciuki_dosvm_command.version", __builtin_offsetof(struct ciuki_dosvm_command, version), 0u},
    {"offsetof.ciuki_dosvm_command.size", __builtin_offsetof(struct ciuki_dosvm_command, size), 4u},
    {"offsetof.ciuki_dosvm_command.id", __builtin_offsetof(struct ciuki_dosvm_command, id), 8u},
    {"offsetof.ciuki_dosvm_command.generation", __builtin_offsetof(struct ciuki_dosvm_command, generation), 12u},
    {"offsetof.ciuki_dosvm_command.surface_fd", __builtin_offsetof(struct ciuki_dosvm_command, surface_fd), 16u},
    {"offsetof.ciuki_dosvm_command.state", __builtin_offsetof(struct ciuki_dosvm_command, state), 20u},
    {"offsetof.ciuki_dosvm_command.reason", __builtin_offsetof(struct ciuki_dosvm_command, reason), 24u},
    {"offsetof.ciuki_dosvm_command.focused", __builtin_offsetof(struct ciuki_dosvm_command, focused), 28u},
    {"offsetof.ciuki_dosvm_command.changed", __builtin_offsetof(struct ciuki_dosvm_command, changed), 32u},
    {"offsetof.ciuki_dosvm_command.video_mode", __builtin_offsetof(struct ciuki_dosvm_command, video_mode), 36u},
    {"offsetof.ciuki_dosvm_command.name", __builtin_offsetof(struct ciuki_dosvm_command, name), 40u},
    {"offsetof.ciuki_dosvm_command.event", __builtin_offsetof(struct ciuki_dosvm_command, event), 72u},
    {"offsetof.ciuki_dosvm_command.policy", __builtin_offsetof(struct ciuki_dosvm_command, policy), 72u},
    {"offsetof.ciuki_dosvm_command.text_chunk", __builtin_offsetof(struct ciuki_dosvm_command, text_chunk), 72u},
    {"offsetof.ciuki_dosvm_command.exit_status", __builtin_offsetof(struct ciuki_dosvm_command, exit_status), 72u},
    {"offsetof.ciuki_dosvm_command.damage", __builtin_offsetof(struct ciuki_dosvm_command, damage), 112u},
    {"offsetof.ciuki_dosvm_command.limits", __builtin_offsetof(struct ciuki_dosvm_command, limits), 112u},
    {"offsetof.ciuki_dosvm_command.port_routes", __builtin_offsetof(struct ciuki_dosvm_command, port_routes), 132u},
    {"offsetof.ciuki_dosvm_command.cpu_flags", __builtin_offsetof(struct ciuki_dosvm_command, cpu_flags), 128u},
    {"constant.CIUKI_AUDIO_VERSION", (uint32_t)(CIUKI_AUDIO_VERSION), 1u},
    {"constant.CIUKI_AUDIO_U8", (uint32_t)(CIUKI_AUDIO_U8), 1u},
    {"constant.CIUKI_AUDIO_S16LE", (uint32_t)(CIUKI_AUDIO_S16LE), 2u},
    {"constant.AUDIO_GET_CAPS", (uint32_t)(AUDIO_GET_CAPS), 16641u},
    {"constant.AUDIO_SET_FORMAT", (uint32_t)(AUDIO_SET_FORMAT), 16642u},
    {"constant.AUDIO_GET_STATUS", (uint32_t)(AUDIO_GET_STATUS), 16643u},
    {"constant.AUDIO_SET_GAIN", (uint32_t)(AUDIO_SET_GAIN), 16644u},
    {"constant.AUDIO_DRAIN", (uint32_t)(AUDIO_DRAIN), 16645u},
    {"constant.AUDIO_RESET", (uint32_t)(AUDIO_RESET), 16646u},
    {"constant.AUDIO_REFILL_READ", (uint32_t)(AUDIO_REFILL_READ), 16647u},
    {"constant.AUDIO_GET_PRODUCER", (uint32_t)(AUDIO_GET_PRODUCER), 16648u},
    {"constant.CIUKI_AUDIO_PRODUCER_BEHIND", (uint32_t)(CIUKI_AUDIO_PRODUCER_BEHIND), 1u},
    {"constant.AUDIO_SET_PRODUCER_TARGET", (uint32_t)(AUDIO_SET_PRODUCER_TARGET), 16658u},
    {"sizeof.ciuki_audio_producer_target", sizeof(struct ciuki_audio_producer_target), 16u},
    {"alignof.ciuki_audio_producer_target", _Alignof(struct ciuki_audio_producer_target), 4u},
    {"offsetof.ciuki_audio_producer_target.version", __builtin_offsetof(struct ciuki_audio_producer_target, version), 0u},
    {"offsetof.ciuki_audio_producer_target.size", __builtin_offsetof(struct ciuki_audio_producer_target, size), 4u},
    {"offsetof.ciuki_audio_producer_target.output_frames", __builtin_offsetof(struct ciuki_audio_producer_target, output_frames), 8u},
    {"offsetof.ciuki_audio_producer_target.reserved", __builtin_offsetof(struct ciuki_audio_producer_target, reserved), 12u},
    {"constant.CIUKI_AUDIO_PRODUCER_BOOSTED", (uint32_t)(CIUKI_AUDIO_PRODUCER_BOOSTED), 2u},
    {"constant.CIUKI_AUDIO_PRODUCER_OVER_BUDGET", (uint32_t)(CIUKI_AUDIO_PRODUCER_OVER_BUDGET), 4u},
    {"constant.MIXER_GET_MASTER", (uint32_t)(MIXER_GET_MASTER), 16897u},
    {"constant.MIXER_SET_MASTER", (uint32_t)(MIXER_SET_MASTER), 16898u},
    {"constant.CIUKI_MIXER_DEFAULTS", (uint32_t)(CIUKI_MIXER_DEFAULTS), 0u},
    {"constant.CIUKI_MIXER_SAVED", (uint32_t)(CIUKI_MIXER_SAVED), 1u},
    {"constant.CIUKI_MIXER_UNSAVED", (uint32_t)(CIUKI_MIXER_UNSAVED), 2u},
    {"sizeof.ciuki_audio_caps", sizeof(struct ciuki_audio_caps), 80u},
    {"alignof.ciuki_audio_caps", _Alignof(struct ciuki_audio_caps), 4u},
    {"offsetof.ciuki_audio_caps.version", __builtin_offsetof(struct ciuki_audio_caps, version), 0u},
    {"offsetof.ciuki_audio_caps.size", __builtin_offsetof(struct ciuki_audio_caps, size), 4u},
    {"offsetof.ciuki_audio_caps.formats", __builtin_offsetof(struct ciuki_audio_caps, formats), 8u},
    {"offsetof.ciuki_audio_caps.min_rate", __builtin_offsetof(struct ciuki_audio_caps, min_rate), 12u},
    {"offsetof.ciuki_audio_caps.max_rate", __builtin_offsetof(struct ciuki_audio_caps, max_rate), 16u},
    {"offsetof.ciuki_audio_caps.output_rate", __builtin_offsetof(struct ciuki_audio_caps, output_rate), 20u},
    {"offsetof.ciuki_audio_caps.max_streams", __builtin_offsetof(struct ciuki_audio_caps, max_streams), 24u},
    {"offsetof.ciuki_audio_caps.ring_frames", __builtin_offsetof(struct ciuki_audio_caps, ring_frames), 28u},
    {"offsetof.ciuki_audio_caps.period_frames", __builtin_offsetof(struct ciuki_audio_caps, period_frames), 32u},
    {"offsetof.ciuki_audio_caps.published_periods", __builtin_offsetof(struct ciuki_audio_caps, published_periods), 36u},
    {"offsetof.ciuki_audio_caps.backend", __builtin_offsetof(struct ciuki_audio_caps, backend), 40u},
    {"offsetof.ciuki_audio_caps.generation", __builtin_offsetof(struct ciuki_audio_caps, generation), 44u},
    {"offsetof.ciuki_audio_caps.vendor", __builtin_offsetof(struct ciuki_audio_caps, vendor), 48u},
    {"offsetof.ciuki_audio_caps.device", __builtin_offsetof(struct ciuki_audio_caps, device), 52u},
    {"offsetof.ciuki_audio_caps.subsystem", __builtin_offsetof(struct ciuki_audio_caps, subsystem), 56u},
    {"offsetof.ciuki_audio_caps.revision", __builtin_offsetof(struct ciuki_audio_caps, revision), 60u},
    {"offsetof.ciuki_audio_caps.codec_id", __builtin_offsetof(struct ciuki_audio_caps, codec_id), 64u},
    {"offsetof.ciuki_audio_caps.drain_ms", __builtin_offsetof(struct ciuki_audio_caps, drain_ms), 68u},
    {"offsetof.ciuki_audio_caps.reserved", __builtin_offsetof(struct ciuki_audio_caps, reserved), 72u},
    {"sizeof.ciuki_audio_format", sizeof(struct ciuki_audio_format), 32u},
    {"alignof.ciuki_audio_format", _Alignof(struct ciuki_audio_format), 4u},
    {"offsetof.ciuki_audio_format.version", __builtin_offsetof(struct ciuki_audio_format, version), 0u},
    {"offsetof.ciuki_audio_format.size", __builtin_offsetof(struct ciuki_audio_format, size), 4u},
    {"offsetof.ciuki_audio_format.rate", __builtin_offsetof(struct ciuki_audio_format, rate), 8u},
    {"offsetof.ciuki_audio_format.format", __builtin_offsetof(struct ciuki_audio_format, format), 12u},
    {"offsetof.ciuki_audio_format.channels", __builtin_offsetof(struct ciuki_audio_format, channels), 16u},
    {"offsetof.ciuki_audio_format.output_rate", __builtin_offsetof(struct ciuki_audio_format, output_rate), 20u},
    {"offsetof.ciuki_audio_format.reserved", __builtin_offsetof(struct ciuki_audio_format, reserved), 24u},
    {"sizeof.ciuki_audio_gain", sizeof(struct ciuki_audio_gain), 24u},
    {"alignof.ciuki_audio_gain", _Alignof(struct ciuki_audio_gain), 4u},
    {"offsetof.ciuki_audio_gain.version", __builtin_offsetof(struct ciuki_audio_gain, version), 0u},
    {"offsetof.ciuki_audio_gain.size", __builtin_offsetof(struct ciuki_audio_gain, size), 4u},
    {"offsetof.ciuki_audio_gain.left", __builtin_offsetof(struct ciuki_audio_gain, left), 8u},
    {"offsetof.ciuki_audio_gain.right", __builtin_offsetof(struct ciuki_audio_gain, right), 12u},
    {"offsetof.ciuki_audio_gain.reserved", __builtin_offsetof(struct ciuki_audio_gain, reserved), 16u},
    {"sizeof.ciuki_audio_command", sizeof(struct ciuki_audio_command), 16u},
    {"alignof.ciuki_audio_command", _Alignof(struct ciuki_audio_command), 4u},
    {"offsetof.ciuki_audio_command.version", __builtin_offsetof(struct ciuki_audio_command, version), 0u},
    {"offsetof.ciuki_audio_command.size", __builtin_offsetof(struct ciuki_audio_command, size), 4u},
    {"offsetof.ciuki_audio_command.reserved", __builtin_offsetof(struct ciuki_audio_command, reserved), 8u},
    {"sizeof.ciuki_audio_producer", sizeof(struct ciuki_audio_producer), 32u},
    {"alignof.ciuki_audio_producer", _Alignof(struct ciuki_audio_producer), 4u},
    {"offsetof.ciuki_audio_producer.version", __builtin_offsetof(struct ciuki_audio_producer, version), 0u},
    {"offsetof.ciuki_audio_producer.size", __builtin_offsetof(struct ciuki_audio_producer, size), 4u},
    {"offsetof.ciuki_audio_producer.flags", __builtin_offsetof(struct ciuki_audio_producer, flags), 8u},
    {"offsetof.ciuki_audio_producer.boosts", __builtin_offsetof(struct ciuki_audio_producer, boosts), 12u},
    {"offsetof.ciuki_audio_producer.over_budget", __builtin_offsetof(struct ciuki_audio_producer, over_budget), 16u},
    {"offsetof.ciuki_audio_producer.producers", __builtin_offsetof(struct ciuki_audio_producer, producers), 20u},
    {"offsetof.ciuki_audio_producer.boost_us", __builtin_offsetof(struct ciuki_audio_producer, boost_us), 24u},
    {"sizeof.ciuki_audio_status", sizeof(struct ciuki_audio_status), 112u},
    {"alignof.ciuki_audio_status", _Alignof(struct ciuki_audio_status), 4u},
    {"offsetof.ciuki_audio_status.version", __builtin_offsetof(struct ciuki_audio_status, version), 0u},
    {"offsetof.ciuki_audio_status.size", __builtin_offsetof(struct ciuki_audio_status, size), 4u},
    {"offsetof.ciuki_audio_status.queued_frames", __builtin_offsetof(struct ciuki_audio_status, queued_frames), 8u},
    {"offsetof.ciuki_audio_status.state", __builtin_offsetof(struct ciuki_audio_status, state), 12u},
    {"offsetof.ciuki_audio_status.output_rate", __builtin_offsetof(struct ciuki_audio_status, output_rate), 16u},
    {"offsetof.ciuki_audio_status.generation", __builtin_offsetof(struct ciuki_audio_status, generation), 20u},
    {"offsetof.ciuki_audio_status.accepted_frames", __builtin_offsetof(struct ciuki_audio_status, accepted_frames), 24u},
    {"offsetof.ciuki_audio_status.consumed_frames", __builtin_offsetof(struct ciuki_audio_status, consumed_frames), 32u},
    {"offsetof.ciuki_audio_status.output_frames", __builtin_offsetof(struct ciuki_audio_status, output_frames), 40u},
    {"offsetof.ciuki_audio_status.fetched_frames", __builtin_offsetof(struct ciuki_audio_status, fetched_frames), 48u},
    {"offsetof.ciuki_audio_status.source_starvation", __builtin_offsetof(struct ciuki_audio_status, source_starvation), 56u},
    {"offsetof.ciuki_audio_status.fifo_errors", __builtin_offsetof(struct ciuki_audio_status, fifo_errors), 64u},
    {"offsetof.ciuki_audio_status.dma_halts", __builtin_offsetof(struct ciuki_audio_status, dma_halts), 72u},
    {"offsetof.ciuki_audio_status.deadline_misses", __builtin_offsetof(struct ciuki_audio_status, deadline_misses), 80u},
    {"offsetof.ciuki_audio_status.last_error", __builtin_offsetof(struct ciuki_audio_status, last_error), 88u},
    {"offsetof.ciuki_audio_status.stream_generation", __builtin_offsetof(struct ciuki_audio_status, stream_generation), 92u},
    {"offsetof.ciuki_audio_status.max_service_us", __builtin_offsetof(struct ciuki_audio_status, max_service_us), 96u},
    {"offsetof.ciuki_audio_status.max_irq_us", __builtin_offsetof(struct ciuki_audio_status, max_irq_us), 100u},
    {"offsetof.ciuki_audio_status.transport_frames", __builtin_offsetof(struct ciuki_audio_status, transport_frames), 104u},
    {"offsetof.ciuki_audio_status.latency_frames", __builtin_offsetof(struct ciuki_audio_status, latency_frames), 108u},
    {"constant.MIXER_SET_MIDI_MAP", MIXER_SET_MIDI_MAP, 16911u},
    {"constant.MIXER_GET_MIDI_MAP", MIXER_GET_MIDI_MAP, 16912u},
    {"constant.CIUKI_MIDI_SYNTH", CIUKI_MIDI_SYNTH, 0u},
    {"constant.CIUKI_MIDI_FM", CIUKI_MIDI_FM, 1u},
    {"constant.CIUKI_MIDI_CHANNELS", CIUKI_MIDI_CHANNELS, 16u},
    {"sizeof.ciuki_midi_map", sizeof(struct ciuki_midi_map), 80u},
    {"alignof.ciuki_midi_map", _Alignof(struct ciuki_midi_map), 4u},
    {"offsetof.ciuki_midi_map.version", __builtin_offsetof(struct ciuki_midi_map, version), 0u},
    {"offsetof.ciuki_midi_map.size", __builtin_offsetof(struct ciuki_midi_map, size), 4u},
    {"offsetof.ciuki_midi_map.enabled", __builtin_offsetof(struct ciuki_midi_map, enabled), 8u},
    {"offsetof.ciuki_midi_map.channel", __builtin_offsetof(struct ciuki_midi_map, channel), 12u},
    {"offsetof.ciuki_midi_map.reserved", __builtin_offsetof(struct ciuki_midi_map, reserved), 76u},
    {"constant.MIXER_SYNTH_CONTROL", MIXER_SYNTH_CONTROL, 16910u},
    {"constant.CIUKI_SYNTH_CLAIM", CIUKI_SYNTH_CLAIM, 1u},
    {"constant.CIUKI_SYNTH_POLL", CIUKI_SYNTH_POLL, 2u},
    {"constant.CIUKI_SYNTH_RELEASE", CIUKI_SYNTH_RELEASE, 3u},
    {"constant.CIUKI_SYNTH_RESET", CIUKI_SYNTH_RESET, 256u},
    {"constant.CIUKI_SYNTH_CLOSE", CIUKI_SYNTH_CLOSE, 257u},
    {"constant.CIUKI_SYNTH_GAIN", CIUKI_SYNTH_GAIN, 65536u},
    {"constant.CIUKI_SYNTH_EVENTS", CIUKI_SYNTH_EVENTS, 64u},
    {"constant.CIUKI_SYNTH_SOURCES", CIUKI_SYNTH_SOURCES, 64u},
    {"constant.CIUKI_SYNTH_WAIT_MAX", CIUKI_SYNTH_WAIT_MAX, 1000u},
    {"sizeof.ciuki_synth_event", sizeof(struct ciuki_synth_event), 8u},
    {"alignof.ciuki_synth_event", _Alignof(struct ciuki_synth_event), 4u},
    {"offsetof.ciuki_synth_event.source", __builtin_offsetof(struct ciuki_synth_event, source), 0u},
    {"offsetof.ciuki_synth_event.byte", __builtin_offsetof(struct ciuki_synth_event, byte), 4u},
    {"sizeof.ciuki_synth_batch", sizeof(struct ciuki_synth_batch), 544u},
    {"alignof.ciuki_synth_batch", _Alignof(struct ciuki_synth_batch), 4u},
    {"offsetof.ciuki_synth_batch.version", __builtin_offsetof(struct ciuki_synth_batch, version), 0u},
    {"offsetof.ciuki_synth_batch.size", __builtin_offsetof(struct ciuki_synth_batch, size), 4u},
    {"offsetof.ciuki_synth_batch.action", __builtin_offsetof(struct ciuki_synth_batch, action), 8u},
    {"offsetof.ciuki_synth_batch.enabled", __builtin_offsetof(struct ciuki_synth_batch, enabled), 12u},
    {"offsetof.ciuki_synth_batch.wait_ms", __builtin_offsetof(struct ciuki_synth_batch, wait_ms), 16u},
    {"offsetof.ciuki_synth_batch.count", __builtin_offsetof(struct ciuki_synth_batch, count), 20u},
    {"offsetof.ciuki_synth_batch.generation", __builtin_offsetof(struct ciuki_synth_batch, generation), 24u},
    {"offsetof.ciuki_synth_batch.events", __builtin_offsetof(struct ciuki_synth_batch, events), 28u},
    {"offsetof.ciuki_synth_batch.reserved", __builtin_offsetof(struct ciuki_synth_batch, reserved), 540u},
    {"constant.CIUKI_USER_INPUT_VERSION", CIUKI_USER_INPUT_VERSION, 1u},
    {"constant.CIUKI_USER_INPUT_REGISTER", CIUKI_USER_INPUT_REGISTER, 1u},
    {"constant.CIUKI_USER_INPUT_GET", CIUKI_USER_INPUT_GET, 2u},
    {"constant.CIUKI_USER_INPUT_SET", CIUKI_USER_INPUT_SET, 3u},
    {"constant.CIUKI_USER_INPUT_ATTACH", CIUKI_USER_INPUT_ATTACH, 4u},
    {"constant.CIUKI_USER_INPUT_DETACH", CIUKI_USER_INPUT_DETACH, 5u},
    {"constant.CIUKI_USER_INPUT_REMOVE", CIUKI_USER_INPUT_REMOVE, 6u},
    {"constant.CIUKI_USER_INPUT_CHECK", CIUKI_USER_INPUT_CHECK, 7u},
    {"constant.CIUKI_USER_INPUT_FOCUS", CIUKI_USER_INPUT_FOCUS, 1u},
    {"constant.CIUKI_USER_INPUT_ACTIVE", CIUKI_USER_INPUT_ACTIVE, 2u},
    {"constant.CIUKI_USER_INPUT_CAPTURE", CIUKI_USER_INPUT_CAPTURE, 4u},
    {"constant.CIUKI_USER_INPUT_KEYS", CIUKI_USER_INPUT_KEYS, 8u},
    {"constant.CIUKI_USER_INPUT_PRIVATE", CIUKI_USER_INPUT_PRIVATE, 16u},
    {"sizeof.ciuki_user_input", sizeof(struct ciuki_user_input), 120u},
    {"alignof.ciuki_user_input", _Alignof(struct ciuki_user_input), 4u},
    {"offsetof.ciuki_user_input.version", __builtin_offsetof(struct ciuki_user_input, version), 0u},
    {"offsetof.ciuki_user_input.size", __builtin_offsetof(struct ciuki_user_input, size), 4u},
    {"offsetof.ciuki_user_input.action", __builtin_offsetof(struct ciuki_user_input, action), 8u},
    {"offsetof.ciuki_user_input.tid", __builtin_offsetof(struct ciuki_user_input, tid), 12u},
    {"offsetof.ciuki_user_input.peer_tid", __builtin_offsetof(struct ciuki_user_input, peer_tid), 16u},
    {"offsetof.ciuki_user_input.mask", __builtin_offsetof(struct ciuki_user_input, mask), 20u},
    {"offsetof.ciuki_user_input.group", __builtin_offsetof(struct ciuki_user_input, group), 24u},
    {"offsetof.ciuki_user_input.focus", __builtin_offsetof(struct ciuki_user_input, focus), 28u},
    {"offsetof.ciuki_user_input.focus_tid", __builtin_offsetof(struct ciuki_user_input, focus_tid), 32u},
    {"offsetof.ciuki_user_input.active", __builtin_offsetof(struct ciuki_user_input, active), 36u},
    {"offsetof.ciuki_user_input.active_tid", __builtin_offsetof(struct ciuki_user_input, active_tid), 40u},
    {"offsetof.ciuki_user_input.capture", __builtin_offsetof(struct ciuki_user_input, capture), 44u},
    {"offsetof.ciuki_user_input.capture_tid", __builtin_offsetof(struct ciuki_user_input, capture_tid), 48u},
    {"offsetof.ciuki_user_input.background", __builtin_offsetof(struct ciuki_user_input, background), 52u},
    {"offsetof.ciuki_user_input.keys", __builtin_offsetof(struct ciuki_user_input, keys), 56u},
    {"constant.MIXER_MIDI_INPUT", MIXER_MIDI_INPUT, 16913u},
    {"constant.CIUKI_MIDI_INPUT_ENUM", CIUKI_MIDI_INPUT_ENUM, 1u},
    {"constant.CIUKI_MIDI_INPUT_OPEN", CIUKI_MIDI_INPUT_OPEN, 2u},
    {"constant.CIUKI_MIDI_INPUT_READ", CIUKI_MIDI_INPUT_READ, 3u},
    {"constant.CIUKI_MIDI_INPUT_CLOSE", CIUKI_MIDI_INPUT_CLOSE, 4u},
    {"constant.CIUKI_MIDI_INPUT_START", CIUKI_MIDI_INPUT_START, 5u},
    {"constant.CIUKI_MIDI_INPUT_STOP", CIUKI_MIDI_INPUT_STOP, 6u},
    {"sizeof.ciuki_midi_input", sizeof(struct ciuki_midi_input), 152u},
    {"alignof.ciuki_midi_input", _Alignof(struct ciuki_midi_input), 4u},
    {"offsetof.ciuki_midi_input.version", __builtin_offsetof(struct ciuki_midi_input, version), 0u},
    {"offsetof.ciuki_midi_input.size", __builtin_offsetof(struct ciuki_midi_input, size), 4u},
    {"offsetof.ciuki_midi_input.action", __builtin_offsetof(struct ciuki_midi_input, action), 8u},
    {"offsetof.ciuki_midi_input.device", __builtin_offsetof(struct ciuki_midi_input, device), 12u},
    {"offsetof.ciuki_midi_input.count", __builtin_offsetof(struct ciuki_midi_input, count), 16u},
    {"offsetof.ciuki_midi_input.data", __builtin_offsetof(struct ciuki_midi_input, data), 20u},
    {"offsetof.ciuki_midi_input.reserved", __builtin_offsetof(struct ciuki_midi_input, reserved), 148u},
    {"sizeof.ciuki_user_input_event", sizeof(struct ciuki_user_input_event), 56u},
    {"alignof.ciuki_user_input_event", _Alignof(struct ciuki_user_input_event), 4u},
    {"offsetof.ciuki_user_input_event.version", __builtin_offsetof(struct ciuki_user_input_event, version), 0u},
    {"offsetof.ciuki_user_input_event.size", __builtin_offsetof(struct ciuki_user_input_event, size), 4u},
    {"offsetof.ciuki_user_input_event.tid", __builtin_offsetof(struct ciuki_user_input_event, tid), 8u},
    {"offsetof.ciuki_user_input_event.focus", __builtin_offsetof(struct ciuki_user_input_event, focus), 12u},
    {"offsetof.ciuki_user_input_event.event", __builtin_offsetof(struct ciuki_user_input_event, event), 16u},
    {"constant.AUDIO_MIDI_WRITE", AUDIO_MIDI_WRITE, 16656u},
    {"constant.AUDIO_CAPTURE_SELECT", AUDIO_CAPTURE_SELECT, 16661u},
    {"constant.AUDIO_PLAYBACK_SELECT", AUDIO_PLAYBACK_SELECT, 16660u},
    {"constant.AUDIO_MIDI_SELECT", AUDIO_MIDI_SELECT, 16659u},
    {"constant.CIUKI_MIDI_BYTES", CIUKI_MIDI_BYTES, 128u},
    {"sizeof.ciuki_midi_data", sizeof(struct ciuki_midi_data), 152u},
    {"alignof.ciuki_midi_data", _Alignof(struct ciuki_midi_data), 4u},
    {"offsetof.ciuki_midi_data.version", __builtin_offsetof(struct ciuki_midi_data, version), 0u},
    {"offsetof.ciuki_midi_data.size", __builtin_offsetof(struct ciuki_midi_data, size), 4u},
    {"offsetof.ciuki_midi_data.bytes", __builtin_offsetof(struct ciuki_midi_data, bytes), 8u},
    {"offsetof.ciuki_midi_data.accepted", __builtin_offsetof(struct ciuki_midi_data, accepted), 12u},
    {"offsetof.ciuki_midi_data.data", __builtin_offsetof(struct ciuki_midi_data, data), 16u},
    {"offsetof.ciuki_midi_data.reserved", __builtin_offsetof(struct ciuki_midi_data, reserved), 144u},
    {"constant.AUDIO_CAPTURE_CAPS", AUDIO_CAPTURE_CAPS, 16649u},
    {"constant.AUDIO_CAPTURE_START", AUDIO_CAPTURE_START, 16650u},
    {"constant.AUDIO_CAPTURE_READ", AUDIO_CAPTURE_READ, 16651u},
    {"constant.AUDIO_CAPTURE_STOP", AUDIO_CAPTURE_STOP, 16652u},
    {"constant.CIUKI_CAPTURE_MIC", CIUKI_CAPTURE_MIC, 0u},
    {"constant.CIUKI_CAPTURE_LINE", CIUKI_CAPTURE_LINE, 1u},
    {"constant.CIUKI_CAPTURE_FRAMES", CIUKI_CAPTURE_FRAMES, 128u},
    {"sizeof.ciuki_audio_capture", sizeof(struct ciuki_audio_capture), 40u},
    {"alignof.ciuki_audio_capture", _Alignof(struct ciuki_audio_capture), 4u},
    {"offsetof.ciuki_audio_capture.version", __builtin_offsetof(struct ciuki_audio_capture, version), 0u},
    {"offsetof.ciuki_audio_capture.size", __builtin_offsetof(struct ciuki_audio_capture, size), 4u},
    {"offsetof.ciuki_audio_capture.source", __builtin_offsetof(struct ciuki_audio_capture, source), 8u},
    {"offsetof.ciuki_audio_capture.gain", __builtin_offsetof(struct ciuki_audio_capture, gain), 12u},
    {"offsetof.ciuki_audio_capture.rate", __builtin_offsetof(struct ciuki_audio_capture, rate), 16u},
    {"offsetof.ciuki_audio_capture.channels", __builtin_offsetof(struct ciuki_audio_capture, channels), 20u},
    {"offsetof.ciuki_audio_capture.format", __builtin_offsetof(struct ciuki_audio_capture, format), 24u},
    {"offsetof.ciuki_audio_capture.available", __builtin_offsetof(struct ciuki_audio_capture, available), 28u},
    {"offsetof.ciuki_audio_capture.reserved", __builtin_offsetof(struct ciuki_audio_capture, reserved), 32u},
    {"sizeof.ciuki_audio_capture_data", sizeof(struct ciuki_audio_capture_data), 536u},
    {"alignof.ciuki_audio_capture_data", _Alignof(struct ciuki_audio_capture_data), 4u},
    {"offsetof.ciuki_audio_capture_data.version", __builtin_offsetof(struct ciuki_audio_capture_data, version), 0u},
    {"offsetof.ciuki_audio_capture_data.size", __builtin_offsetof(struct ciuki_audio_capture_data, size), 4u},
    {"offsetof.ciuki_audio_capture_data.frames", __builtin_offsetof(struct ciuki_audio_capture_data, frames), 8u},
    {"offsetof.ciuki_audio_capture_data.captured", __builtin_offsetof(struct ciuki_audio_capture_data, captured), 12u},
    {"offsetof.ciuki_audio_capture_data.pcm", __builtin_offsetof(struct ciuki_audio_capture_data, pcm), 16u},
    {"offsetof.ciuki_audio_capture_data.reserved", __builtin_offsetof(struct ciuki_audio_capture_data, reserved), 528u},
    {"sizeof.ciuki_mixer_master", sizeof(struct ciuki_mixer_master), 32u},
    {"sizeof.ciuki_audio_diagnostics", sizeof(struct ciuki_audio_diagnostics), 64u},
    {"alignof.ciuki_audio_diagnostics", _Alignof(struct ciuki_audio_diagnostics), 4u},
    {"offsetof.ciuki_audio_diagnostics.version", __builtin_offsetof(struct ciuki_audio_diagnostics, version), 0u},
    {"offsetof.ciuki_audio_diagnostics.size", __builtin_offsetof(struct ciuki_audio_diagnostics, size), 4u},
    {"offsetof.ciuki_audio_diagnostics.codec_id", __builtin_offsetof(struct ciuki_audio_diagnostics, codec_id), 8u},
    {"offsetof.ciuki_audio_diagnostics.controller", __builtin_offsetof(struct ciuki_audio_diagnostics, controller), 12u},
    {"offsetof.ciuki_audio_diagnostics.flags", __builtin_offsetof(struct ciuki_audio_diagnostics, flags), 16u},
    {"offsetof.ciuki_audio_diagnostics.irq_line", __builtin_offsetof(struct ciuki_audio_diagnostics, irq_line), 20u},
    {"offsetof.ciuki_audio_diagnostics.civ", __builtin_offsetof(struct ciuki_audio_diagnostics, civ), 24u},
    {"offsetof.ciuki_audio_diagnostics.picb", __builtin_offsetof(struct ciuki_audio_diagnostics, picb), 28u},
    {"offsetof.ciuki_audio_diagnostics.fetched_frames", __builtin_offsetof(struct ciuki_audio_diagnostics, fetched_frames), 32u},
    {"offsetof.ciuki_audio_diagnostics.irqs", __builtin_offsetof(struct ciuki_audio_diagnostics, irqs), 40u},
    {"offsetof.ciuki_audio_diagnostics.last_error", __builtin_offsetof(struct ciuki_audio_diagnostics, last_error), 48u},
    {"offsetof.ciuki_audio_diagnostics.power", __builtin_offsetof(struct ciuki_audio_diagnostics, power), 52u},
    {"offsetof.ciuki_audio_diagnostics.master", __builtin_offsetof(struct ciuki_audio_diagnostics, master), 54u},
    {"offsetof.ciuki_audio_diagnostics.pcm", __builtin_offsetof(struct ciuki_audio_diagnostics, pcm), 56u},
    {"offsetof.ciuki_audio_diagnostics.rate", __builtin_offsetof(struct ciuki_audio_diagnostics, rate), 58u},
    {"offsetof.ciuki_audio_diagnostics.reserved", __builtin_offsetof(struct ciuki_audio_diagnostics, reserved), 60u},
    {"constant.MIXER_GET_DIAGNOSTICS", MIXER_GET_DIAGNOSTICS, 0x4203u},
    {"constant.MIXER_REFRESH_MASTER", MIXER_REFRESH_MASTER, 0x4204u},
    {"constant.AUDIO_NOTIFY_SOUND", AUDIO_NOTIFY_SOUND, 16657u},
    {"constant.MIXER_GET_SOUND", MIXER_GET_SOUND, 16903u},
    {"constant.MIXER_REPORT_SOUND", MIXER_REPORT_SOUND, 16904u},
    {"constant.MIXER_SET_SENTRY", MIXER_SET_SENTRY, 16905u},
    {"constant.CIUKI_SOUND_NATIVE", CIUKI_SOUND_NATIVE, 1u},
    {"constant.CIUKI_SOUND_PLAYSOUND", CIUKI_SOUND_PLAYSOUND, 2u},
    {"constant.CIUKI_SOUND_WAVEOUT", CIUKI_SOUND_WAVEOUT, 4u},
    {"constant.CIUKI_SOUND_DSOUND", CIUKI_SOUND_DSOUND, 8u},
    {"constant.CIUKI_SOUND_BEEP", CIUKI_SOUND_BEEP, 16u},
    {"constant.CIUKI_SOUND_DOS", CIUKI_SOUND_DOS, 32u},
    {"constant.CIUKI_SOUND_HWND", CIUKI_SOUND_HWND, 1u},
    {"constant.CIUKI_SOUND_FULLSCREEN", CIUKI_SOUND_FULLSCREEN, 2u},
    {"constant.CIUKI_SENTRY_NONE", CIUKI_SENTRY_NONE, 0u},
    {"constant.CIUKI_SENTRY_BORDER", CIUKI_SENTRY_BORDER, 2u},
    {"constant.CIUKI_SENTRY_DISPLAY", CIUKI_SENTRY_DISPLAY, 3u},
    {"sizeof.ciuki_sound_event", sizeof(struct ciuki_sound_event), 32u},
    {"alignof.ciuki_sound_event", _Alignof(struct ciuki_sound_event), 4u},
    {"offsetof.ciuki_sound_event.version", __builtin_offsetof(struct ciuki_sound_event, version), 0u},
    {"offsetof.ciuki_sound_event.size", __builtin_offsetof(struct ciuki_sound_event, size), 4u},
    {"offsetof.ciuki_sound_event.pid", __builtin_offsetof(struct ciuki_sound_event, pid), 8u},
    {"offsetof.ciuki_sound_event.window", __builtin_offsetof(struct ciuki_sound_event, window), 12u},
    {"offsetof.ciuki_sound_event.kind", __builtin_offsetof(struct ciuki_sound_event, kind), 16u},
    {"offsetof.ciuki_sound_event.flags", __builtin_offsetof(struct ciuki_sound_event, flags), 20u},
    {"offsetof.ciuki_sound_event.count", __builtin_offsetof(struct ciuki_sound_event, count), 24u},
    {"offsetof.ciuki_sound_event.reserved", __builtin_offsetof(struct ciuki_sound_event, reserved), 28u},
    {"sizeof.ciuki_sentry_policy", sizeof(struct ciuki_sentry_policy), 16u},
    {"alignof.ciuki_sentry_policy", _Alignof(struct ciuki_sentry_policy), 4u},
    {"offsetof.ciuki_sentry_policy.version", __builtin_offsetof(struct ciuki_sentry_policy, version), 0u},
    {"offsetof.ciuki_sentry_policy.size", __builtin_offsetof(struct ciuki_sentry_policy, size), 4u},
    {"offsetof.ciuki_sentry_policy.effect", __builtin_offsetof(struct ciuki_sentry_policy, effect), 8u},
    {"offsetof.ciuki_sentry_policy.reserved", __builtin_offsetof(struct ciuki_sentry_policy, reserved), 12u},
    {"constant.AUDIO_SET_SOURCE", AUDIO_SET_SOURCE, 0x410du},
    {"constant.AUDIO_CAPTURE_ACQUIRE", AUDIO_CAPTURE_ACQUIRE, 0x410eu},
    {"constant.AUDIO_CAPTURE_RELEASE", AUDIO_CAPTURE_RELEASE, 0x410fu},
    {"constant.MIXER_GET_LINE", MIXER_GET_LINE, 0x4205u},
    {"constant.MIXER_SET_LINE", MIXER_SET_LINE, 0x4206u},
    {"constant.CIUKI_MIXER_WAVE", CIUKI_MIXER_WAVE, 1u},
    {"constant.CIUKI_MIXER_MIDI", CIUKI_MIXER_MIDI, 2u},
    {"constant.CIUKI_MIXER_CD", CIUKI_MIXER_CD, 3u},
    {"constant.CIUKI_MIXER_LINE", CIUKI_MIXER_LINE, 4u},
    {"constant.CIUKI_MIXER_MIC", CIUKI_MIXER_MIC, 5u},
    {"constant.CIUKI_AUDIO_MIXED", CIUKI_AUDIO_MIXED, 6u},
    {"constant.CIUKI_CAPTURE_CD", CIUKI_CAPTURE_CD, 2u},
    {"constant.CIUKI_CAPTURE_MIX", CIUKI_CAPTURE_MIX, 3u},
    {"sizeof.ciuki_audio_route", sizeof(struct ciuki_audio_route), 16u},
    {"alignof.ciuki_audio_route", _Alignof(struct ciuki_audio_route), 4u},
    {"offsetof.ciuki_audio_route.version", __builtin_offsetof(struct ciuki_audio_route, version), 0u},
    {"offsetof.ciuki_audio_route.size", __builtin_offsetof(struct ciuki_audio_route, size), 4u},
    {"offsetof.ciuki_audio_route.source", __builtin_offsetof(struct ciuki_audio_route, source), 8u},
    {"offsetof.ciuki_audio_route.reserved", __builtin_offsetof(struct ciuki_audio_route, reserved), 12u},
    {"constant.CIUKI_MIXER_MIC_BOOST", CIUKI_MIXER_MIC_BOOST, 6u},
    {"constant.CIUKI_MIXER_BASS", CIUKI_MIXER_BASS, 7u},
    {"constant.CIUKI_MIXER_TREBLE", CIUKI_MIXER_TREBLE, 8u},
    {"sizeof.ciuki_mixer_line", sizeof(struct ciuki_mixer_line), 40u},
    {"alignof.ciuki_mixer_line", _Alignof(struct ciuki_mixer_line), 4u},
    {"offsetof.ciuki_mixer_line.version", __builtin_offsetof(struct ciuki_mixer_line, version), 0u},
    {"offsetof.ciuki_mixer_line.size", __builtin_offsetof(struct ciuki_mixer_line, size), 4u},
    {"offsetof.ciuki_mixer_line.line", __builtin_offsetof(struct ciuki_mixer_line, line), 8u},
    {"offsetof.ciuki_mixer_line.recording", __builtin_offsetof(struct ciuki_mixer_line, recording), 12u},
    {"offsetof.ciuki_mixer_line.left", __builtin_offsetof(struct ciuki_mixer_line, left), 16u},
    {"offsetof.ciuki_mixer_line.right", __builtin_offsetof(struct ciuki_mixer_line, right), 20u},
    {"offsetof.ciuki_mixer_line.mute", __builtin_offsetof(struct ciuki_mixer_line, mute), 24u},
    {"offsetof.ciuki_mixer_line.selected", __builtin_offsetof(struct ciuki_mixer_line, selected), 28u},
    {"offsetof.ciuki_mixer_line.available", __builtin_offsetof(struct ciuki_mixer_line, available), 32u},
    {"offsetof.ciuki_mixer_line.reserved", __builtin_offsetof(struct ciuki_mixer_line, reserved), 36u},
    {"constant.CIUKI_AUDIO_DIAG_READY", CIUKI_AUDIO_DIAG_READY, 1u},
    {"constant.CIUKI_AUDIO_DIAG_RUNNING", CIUKI_AUDIO_DIAG_RUNNING, 2u},
    {"constant.CIUKI_AUDIO_DIAG_QUARANTINE", CIUKI_AUDIO_DIAG_QUARANTINE, 4u},
    {"constant.CIUKI_AUDIO_DIAG_VM_ACTIVE", CIUKI_AUDIO_DIAG_VM_ACTIVE, 8u},
    {"alignof.ciuki_mixer_master", _Alignof(struct ciuki_mixer_master), 4u},
    {"offsetof.ciuki_mixer_master.version", __builtin_offsetof(struct ciuki_mixer_master, version), 0u},
    {"offsetof.ciuki_mixer_master.size", __builtin_offsetof(struct ciuki_mixer_master, size), 4u},
    {"offsetof.ciuki_mixer_master.left", __builtin_offsetof(struct ciuki_mixer_master, left), 8u},
    {"offsetof.ciuki_mixer_master.right", __builtin_offsetof(struct ciuki_mixer_master, right), 12u},
    {"offsetof.ciuki_mixer_master.mute", __builtin_offsetof(struct ciuki_mixer_master, mute), 16u},
    {"offsetof.ciuki_mixer_master.save_state", __builtin_offsetof(struct ciuki_mixer_master, save_state), 20u},
    {"offsetof.ciuki_mixer_master.save_error", __builtin_offsetof(struct ciuki_mixer_master, save_error), 24u},
    {"offsetof.ciuki_mixer_master.reserved", __builtin_offsetof(struct ciuki_mixer_master, reserved), 28u},
    {"constant.CIUKI_SYS_PROC_LIST", (uint32_t)(CIUKI_SYS_PROC_LIST), 70u},
    {"constant.CIUKI_SYS_PROC_TERMINATE", (uint32_t)(CIUKI_SYS_PROC_TERMINATE), 71u},
    {"constant.CIUKI_RESOURCE_STATUS_VERSION", CIUKI_RESOURCE_STATUS_VERSION, 4u},
    {"sizeof.ciuki_resource_status", sizeof(struct ciuki_resource_status), 48u},
    {"alignof.ciuki_resource_status", _Alignof(struct ciuki_resource_status), 4u},
    {"offsetof.ciuki_resource_status.version", __builtin_offsetof(struct ciuki_resource_status, version), 0u},
    {"offsetof.ciuki_resource_status.size", __builtin_offsetof(struct ciuki_resource_status, size), 4u},
    {"offsetof.ciuki_resource_status.commit_available_pages", __builtin_offsetof(struct ciuki_resource_status, commit_available_pages), 8u},
    {"offsetof.ciuki_resource_status.free_pages", __builtin_offsetof(struct ciuki_resource_status, free_pages), 16u},
    {"offsetof.ciuki_resource_status.low_pages", __builtin_offsetof(struct ciuki_resource_status, low_pages), 20u},
    {"offsetof.ciuki_resource_status.high_pages", __builtin_offsetof(struct ciuki_resource_status, high_pages), 24u},
    {"offsetof.ciuki_resource_status.pressure", __builtin_offsetof(struct ciuki_resource_status, pressure), 28u},
    {"offsetof.ciuki_resource_status.reclaim_episodes", __builtin_offsetof(struct ciuki_resource_status, reclaim_episodes), 32u},
    {"offsetof.ciuki_resource_status.reclaim_stalls", __builtin_offsetof(struct ciuki_resource_status, reclaim_stalls), 36u},
    {"offsetof.ciuki_resource_status.fullscreen", __builtin_offsetof(struct ciuki_resource_status, fullscreen), 40u},
    {"offsetof.ciuki_resource_status.interactive", __builtin_offsetof(struct ciuki_resource_status, interactive), 44u},
    {"constant.CIUKI_PROC_VERSION", (uint32_t)(CIUKI_PROC_VERSION), 1u},
    {"constant.CIUKI_PROC_NAME_MAX", (uint32_t)(CIUKI_PROC_NAME_MAX), 32u},
    {"constant.CIUKI_PROC_LIVE", (uint32_t)(CIUKI_PROC_LIVE), 1u},
    {"constant.CIUKI_PROC_STOPPING", (uint32_t)(CIUKI_PROC_STOPPING), 2u},
    {"constant.CIUKI_PROC_ZOMBIE", (uint32_t)(CIUKI_PROC_ZOMBIE), 3u},
    {"constant.CIUKI_PROC_LIST_MIN", (uint32_t)(CIUKI_PROC_LIST_MIN), 64u},
    {"constant.CIUKI_PROC_LIST_MAX", (uint32_t)(CIUKI_PROC_LIST_MAX), 65536u},
    {"constant.CIUKI_PROC_NO_AUTHORITY", (uint32_t)(CIUKI_PROC_NO_AUTHORITY), 4294967295u},
    {"constant.CIUKI_PROC_LIST_SESSIONS", (uint32_t)(CIUKI_PROC_LIST_SESSIONS), 1u},
    {"constant.CIUKI_PROC_SESSION_VERSION", (uint32_t)(CIUKI_PROC_SESSION_VERSION), 2u},
    {"constant.CIUKI_PROC_LIST_CREATORS", (uint32_t)(CIUKI_PROC_LIST_CREATORS), 2u},
    {"constant.CIUKI_PROC_CREATOR_VERSION", (uint32_t)(CIUKI_PROC_CREATOR_VERSION), 3u},
    {"constant.CIUKI_PROC_CREATORS", (uint32_t)(CIUKI_PROC_CREATORS), 4u},
    {"sizeof.ciuki_proc_system", sizeof(struct ciuki_proc_system), 64u},
    {"alignof.ciuki_proc_system", _Alignof(struct ciuki_proc_system), 4u},
    {"offsetof.ciuki_proc_system.version", __builtin_offsetof(struct ciuki_proc_system, version), 0u},
    {"offsetof.ciuki_proc_system.size", __builtin_offsetof(struct ciuki_proc_system, size), 4u},
    {"offsetof.ciuki_proc_system.tick_hz", __builtin_offsetof(struct ciuki_proc_system, tick_hz), 8u},
    {"offsetof.ciuki_proc_system.records", __builtin_offsetof(struct ciuki_proc_system, records), 12u},
    {"offsetof.ciuki_proc_system.total_ticks", __builtin_offsetof(struct ciuki_proc_system, total_ticks), 16u},
    {"offsetof.ciuki_proc_system.idle_ticks", __builtin_offsetof(struct ciuki_proc_system, idle_ticks), 24u},
    {"offsetof.ciuki_proc_system.usable_pages", __builtin_offsetof(struct ciuki_proc_system, usable_pages), 32u},
    {"offsetof.ciuki_proc_system.free_pages", __builtin_offsetof(struct ciuki_proc_system, free_pages), 36u},
    {"offsetof.ciuki_proc_system.kheap_pages", __builtin_offsetof(struct ciuki_proc_system, kheap_pages), 40u},
    {"offsetof.ciuki_proc_system.kheap_bytes", __builtin_offsetof(struct ciuki_proc_system, kheap_bytes), 44u},
    {"offsetof.ciuki_proc_system.kheap_high_water", __builtin_offsetof(struct ciuki_proc_system, kheap_high_water), 48u},
    {"offsetof.ciuki_proc_system.processes", __builtin_offsetof(struct ciuki_proc_system, processes), 52u},
    {"offsetof.ciuki_proc_system.disk_read_kib", __builtin_offsetof(struct ciuki_proc_system, disk_read_kib), 56u},
    {"offsetof.ciuki_proc_system.disk_write_kib", __builtin_offsetof(struct ciuki_proc_system, disk_write_kib), 60u},
    {"sizeof.ciuki_proc_record", sizeof(struct ciuki_proc_record), 80u},
    {"alignof.ciuki_proc_record", _Alignof(struct ciuki_proc_record), 4u},
    {"offsetof.ciuki_proc_record.version", __builtin_offsetof(struct ciuki_proc_record, version), 0u},
    {"offsetof.ciuki_proc_record.size", __builtin_offsetof(struct ciuki_proc_record, size), 4u},
    {"offsetof.ciuki_proc_record.pid", __builtin_offsetof(struct ciuki_proc_record, pid), 8u},
    {"offsetof.ciuki_proc_record.ppid", __builtin_offsetof(struct ciuki_proc_record, ppid), 12u},
    {"offsetof.ciuki_proc_record.pgid", __builtin_offsetof(struct ciuki_proc_record, pgid), 16u},
    {"offsetof.ciuki_proc_record.state", __builtin_offsetof(struct ciuki_proc_record, state), 20u},
    {"offsetof.ciuki_proc_record.threads", __builtin_offsetof(struct ciuki_proc_record, threads), 24u},
    {"offsetof.ciuki_proc_record.resident_pages", __builtin_offsetof(struct ciuki_proc_record, resident_pages), 28u},
    {"offsetof.ciuki_proc_record.cpu_ticks", __builtin_offsetof(struct ciuki_proc_record, cpu_ticks), 32u},
    {"offsetof.ciuki_proc_record.start_tick", __builtin_offsetof(struct ciuki_proc_record, start_tick), 40u},
    {"offsetof.ciuki_proc_record.name", __builtin_offsetof(struct ciuki_proc_record, name), 48u},
    {"sizeof.ciuki_proc_session_record", sizeof(struct ciuki_proc_session_record), 96u},
    {"alignof.ciuki_proc_session_record", _Alignof(struct ciuki_proc_session_record), 4u},
    {"offsetof.ciuki_proc_session_record.version", __builtin_offsetof(struct ciuki_proc_session_record, version), 0u},
    {"offsetof.ciuki_proc_session_record.size", __builtin_offsetof(struct ciuki_proc_session_record, size), 4u},
    {"offsetof.ciuki_proc_session_record.pid", __builtin_offsetof(struct ciuki_proc_session_record, pid), 8u},
    {"offsetof.ciuki_proc_session_record.ppid", __builtin_offsetof(struct ciuki_proc_session_record, ppid), 12u},
    {"offsetof.ciuki_proc_session_record.pgid", __builtin_offsetof(struct ciuki_proc_session_record, pgid), 16u},
    {"offsetof.ciuki_proc_session_record.state", __builtin_offsetof(struct ciuki_proc_session_record, state), 20u},
    {"offsetof.ciuki_proc_session_record.threads", __builtin_offsetof(struct ciuki_proc_session_record, threads), 24u},
    {"offsetof.ciuki_proc_session_record.resident_pages", __builtin_offsetof(struct ciuki_proc_session_record, resident_pages), 28u},
    {"offsetof.ciuki_proc_session_record.cpu_ticks", __builtin_offsetof(struct ciuki_proc_session_record, cpu_ticks), 32u},
    {"offsetof.ciuki_proc_session_record.start_tick", __builtin_offsetof(struct ciuki_proc_session_record, start_tick), 40u},
    {"offsetof.ciuki_proc_session_record.name", __builtin_offsetof(struct ciuki_proc_session_record, name), 48u},
    {"offsetof.ciuki_proc_session_record.session_id", __builtin_offsetof(struct ciuki_proc_session_record, session_id), 80u},
    {"offsetof.ciuki_proc_session_record.session_kind", __builtin_offsetof(struct ciuki_proc_session_record, session_kind), 84u},
    {"offsetof.ciuki_proc_session_record.reserved", __builtin_offsetof(struct ciuki_proc_session_record, reserved), 88u},
    {"sizeof.ciuki_proc_creator_record", sizeof(struct ciuki_proc_creator_record), 112u},
    {"alignof.ciuki_proc_creator_record", _Alignof(struct ciuki_proc_creator_record), 4u},
    {"offsetof.ciuki_proc_creator_record.version", __builtin_offsetof(struct ciuki_proc_creator_record, version), 0u},
    {"offsetof.ciuki_proc_creator_record.size", __builtin_offsetof(struct ciuki_proc_creator_record, size), 4u},
    {"offsetof.ciuki_proc_creator_record.pid", __builtin_offsetof(struct ciuki_proc_creator_record, pid), 8u},
    {"offsetof.ciuki_proc_creator_record.ppid", __builtin_offsetof(struct ciuki_proc_creator_record, ppid), 12u},
    {"offsetof.ciuki_proc_creator_record.pgid", __builtin_offsetof(struct ciuki_proc_creator_record, pgid), 16u},
    {"offsetof.ciuki_proc_creator_record.state", __builtin_offsetof(struct ciuki_proc_creator_record, state), 20u},
    {"offsetof.ciuki_proc_creator_record.threads", __builtin_offsetof(struct ciuki_proc_creator_record, threads), 24u},
    {"offsetof.ciuki_proc_creator_record.resident_pages", __builtin_offsetof(struct ciuki_proc_creator_record, resident_pages), 28u},
    {"offsetof.ciuki_proc_creator_record.cpu_ticks", __builtin_offsetof(struct ciuki_proc_creator_record, cpu_ticks), 32u},
    {"offsetof.ciuki_proc_creator_record.start_tick", __builtin_offsetof(struct ciuki_proc_creator_record, start_tick), 40u},
    {"offsetof.ciuki_proc_creator_record.name", __builtin_offsetof(struct ciuki_proc_creator_record, name), 48u},
    {"offsetof.ciuki_proc_creator_record.session_id", __builtin_offsetof(struct ciuki_proc_creator_record, session_id), 80u},
    {"offsetof.ciuki_proc_creator_record.session_kind", __builtin_offsetof(struct ciuki_proc_creator_record, session_kind), 84u},
    {"offsetof.ciuki_proc_creator_record.reserved", __builtin_offsetof(struct ciuki_proc_creator_record, reserved), 88u},
    {"offsetof.ciuki_proc_creator_record.creators", __builtin_offsetof(struct ciuki_proc_creator_record, creators), 96u},
    {"target.sizeof.char", sizeof(char), 1u},
    {"target.sizeof.short", sizeof(short), 2u},
    {"target.sizeof.int", sizeof(int), 4u},
    {"target.sizeof.long", sizeof(long), 4u},
    {"target.sizeof.long long", sizeof(long long), 8u},
    {"target.sizeof.void *", sizeof(void *), 4u},
    {"target.sizeof.float", sizeof(float), 4u},
    {"target.sizeof.double", sizeof(double), 8u},
    {"target.sizeof.long double", sizeof(long double), 12u},
    {"target.alignof.long double", _Alignof(long double), 4u},
    {"target.char_signed", ((char)-1 < 0), 1u},
    {"constant.CIUKI_ABI_VERSION", (uint32_t)(CIUKI_ABI_VERSION), 1u},
    {"constant.__CIUKI_ABI_VERSION__", (uint32_t)(__CIUKI_ABI_VERSION__), 1u},
    {"constant.__CIUKIOS__", (uint32_t)(__CIUKIOS__), 1u},
    {"constant.EPERM", (uint32_t)(EPERM), 1u},
    {"constant.ENOENT", (uint32_t)(ENOENT), 2u},
    {"constant.ESRCH", (uint32_t)(ESRCH), 3u},
    {"constant.EINTR", (uint32_t)(EINTR), 4u},
    {"constant.EIO", (uint32_t)(EIO), 5u},
    {"constant.ENXIO", (uint32_t)(ENXIO), 6u},
    {"constant.E2BIG", (uint32_t)(E2BIG), 7u},
    {"constant.ENOEXEC", (uint32_t)(ENOEXEC), 8u},
    {"constant.EBADF", (uint32_t)(EBADF), 9u},
    {"constant.ECHILD", (uint32_t)(ECHILD), 10u},
    {"constant.EAGAIN", (uint32_t)(EAGAIN), 11u},
    {"constant.ENOMEM", (uint32_t)(ENOMEM), 12u},
    {"constant.EACCES", (uint32_t)(EACCES), 13u},
    {"constant.EFAULT", (uint32_t)(EFAULT), 14u},
    {"constant.EBUSY", (uint32_t)(EBUSY), 16u},
    {"constant.EEXIST", (uint32_t)(EEXIST), 17u},
    {"constant.EXDEV", (uint32_t)(EXDEV), 18u},
    {"constant.ENODEV", (uint32_t)(ENODEV), 19u},
    {"constant.ENOTDIR", (uint32_t)(ENOTDIR), 20u},
    {"constant.EISDIR", (uint32_t)(EISDIR), 21u},
    {"constant.EINVAL", (uint32_t)(EINVAL), 22u},
    {"constant.ENFILE", (uint32_t)(ENFILE), 23u},
    {"constant.EMFILE", (uint32_t)(EMFILE), 24u},
    {"constant.ENOTTY", (uint32_t)(ENOTTY), 25u},
    {"constant.ETXTBSY", (uint32_t)(ETXTBSY), 26u},
    {"constant.EFBIG", (uint32_t)(EFBIG), 27u},
    {"constant.ENOSPC", (uint32_t)(ENOSPC), 28u},
    {"constant.ESPIPE", (uint32_t)(ESPIPE), 29u},
    {"constant.EROFS", (uint32_t)(EROFS), 30u},
    {"constant.EPIPE", (uint32_t)(EPIPE), 32u},
    {"constant.EDOM", (uint32_t)(EDOM), 33u},
    {"constant.ERANGE", (uint32_t)(ERANGE), 34u},
    {"constant.EDEADLK", (uint32_t)(EDEADLK), 35u},
    {"constant.ENAMETOOLONG", (uint32_t)(ENAMETOOLONG), 36u},
    {"constant.ENOSYS", (uint32_t)(ENOSYS), 38u},
    {"constant.ENOTEMPTY", (uint32_t)(ENOTEMPTY), 39u},
    {"constant.ELOOP", (uint32_t)(ELOOP), 40u},
    {"constant.EOVERFLOW", (uint32_t)(EOVERFLOW), 75u},
    {"constant.EILSEQ", (uint32_t)(EILSEQ), 84u},
    {"constant.EMSGSIZE", (uint32_t)(EMSGSIZE), 90u},
    {"constant.EOPNOTSUPP", (uint32_t)(EOPNOTSUPP), 95u},
    {"constant.ETIMEDOUT", (uint32_t)(ETIMEDOUT), 110u},
    {"constant.ECANCELED", (uint32_t)(ECANCELED), 125u},
    {"constant.EWOULDBLOCK", (uint32_t)(EWOULDBLOCK), 11u},
    {"constant.ENOTSUP", (uint32_t)(ENOTSUP), 95u},
    {"constant.CIUKI_EPERM", (uint32_t)(CIUKI_EPERM), 1u},
    {"constant.CIUKI_ENOENT", (uint32_t)(CIUKI_ENOENT), 2u},
    {"constant.CIUKI_ESRCH", (uint32_t)(CIUKI_ESRCH), 3u},
    {"constant.CIUKI_EINTR", (uint32_t)(CIUKI_EINTR), 4u},
    {"constant.CIUKI_EIO", (uint32_t)(CIUKI_EIO), 5u},
    {"constant.CIUKI_ENXIO", (uint32_t)(CIUKI_ENXIO), 6u},
    {"constant.CIUKI_E2BIG", (uint32_t)(CIUKI_E2BIG), 7u},
    {"constant.CIUKI_ENOEXEC", (uint32_t)(CIUKI_ENOEXEC), 8u},
    {"constant.CIUKI_EBADF", (uint32_t)(CIUKI_EBADF), 9u},
    {"constant.CIUKI_ECHILD", (uint32_t)(CIUKI_ECHILD), 10u},
    {"constant.CIUKI_EAGAIN", (uint32_t)(CIUKI_EAGAIN), 11u},
    {"constant.CIUKI_ENOMEM", (uint32_t)(CIUKI_ENOMEM), 12u},
    {"constant.CIUKI_EACCES", (uint32_t)(CIUKI_EACCES), 13u},
    {"constant.CIUKI_EFAULT", (uint32_t)(CIUKI_EFAULT), 14u},
    {"constant.CIUKI_EBUSY", (uint32_t)(CIUKI_EBUSY), 16u},
    {"constant.CIUKI_EEXIST", (uint32_t)(CIUKI_EEXIST), 17u},
    {"constant.CIUKI_EXDEV", (uint32_t)(CIUKI_EXDEV), 18u},
    {"constant.CIUKI_ENODEV", (uint32_t)(CIUKI_ENODEV), 19u},
    {"constant.CIUKI_ENOTDIR", (uint32_t)(CIUKI_ENOTDIR), 20u},
    {"constant.CIUKI_EISDIR", (uint32_t)(CIUKI_EISDIR), 21u},
    {"constant.CIUKI_EINVAL", (uint32_t)(CIUKI_EINVAL), 22u},
    {"constant.CIUKI_ENFILE", (uint32_t)(CIUKI_ENFILE), 23u},
    {"constant.CIUKI_EMFILE", (uint32_t)(CIUKI_EMFILE), 24u},
    {"constant.CIUKI_ENOTTY", (uint32_t)(CIUKI_ENOTTY), 25u},
    {"constant.CIUKI_ETXTBSY", (uint32_t)(CIUKI_ETXTBSY), 26u},
    {"constant.CIUKI_EFBIG", (uint32_t)(CIUKI_EFBIG), 27u},
    {"constant.CIUKI_ENOSPC", (uint32_t)(CIUKI_ENOSPC), 28u},
    {"constant.CIUKI_ESPIPE", (uint32_t)(CIUKI_ESPIPE), 29u},
    {"constant.CIUKI_EROFS", (uint32_t)(CIUKI_EROFS), 30u},
    {"constant.CIUKI_EPIPE", (uint32_t)(CIUKI_EPIPE), 32u},
    {"constant.CIUKI_EDOM", (uint32_t)(CIUKI_EDOM), 33u},
    {"constant.CIUKI_ERANGE", (uint32_t)(CIUKI_ERANGE), 34u},
    {"constant.CIUKI_EDEADLK", (uint32_t)(CIUKI_EDEADLK), 35u},
    {"constant.CIUKI_ENAMETOOLONG", (uint32_t)(CIUKI_ENAMETOOLONG), 36u},
    {"constant.CIUKI_ENOSYS", (uint32_t)(CIUKI_ENOSYS), 38u},
    {"constant.CIUKI_ENOTEMPTY", (uint32_t)(CIUKI_ENOTEMPTY), 39u},
    {"constant.CIUKI_ELOOP", (uint32_t)(CIUKI_ELOOP), 40u},
    {"constant.CIUKI_EOVERFLOW", (uint32_t)(CIUKI_EOVERFLOW), 75u},
    {"constant.CIUKI_EILSEQ", (uint32_t)(CIUKI_EILSEQ), 84u},
    {"constant.CIUKI_EMSGSIZE", (uint32_t)(CIUKI_EMSGSIZE), 90u},
    {"constant.CIUKI_EOPNOTSUPP", (uint32_t)(CIUKI_EOPNOTSUPP), 95u},
    {"constant.CIUKI_ETIMEDOUT", (uint32_t)(CIUKI_ETIMEDOUT), 110u},
    {"constant.CIUKI_ECANCELED", (uint32_t)(CIUKI_ECANCELED), 125u},
    {"constant.CIUKI_EWOULDBLOCK", (uint32_t)(CIUKI_EWOULDBLOCK), 11u},
    {"constant.CIUKI_ENOTSUP", (uint32_t)(CIUKI_ENOTSUP), 95u},
    {"constant.O_RDONLY", (uint32_t)(O_RDONLY), 0u},
    {"constant.O_WRONLY", (uint32_t)(O_WRONLY), 1u},
    {"constant.O_RDWR", (uint32_t)(O_RDWR), 2u},
    {"constant.O_ACCMODE", (uint32_t)(O_ACCMODE), 3u},
    {"constant.O_CREAT", (uint32_t)(O_CREAT), 64u},
    {"constant.O_EXCL", (uint32_t)(O_EXCL), 128u},
    {"constant.O_TRUNC", (uint32_t)(O_TRUNC), 512u},
    {"constant.O_APPEND", (uint32_t)(O_APPEND), 1024u},
    {"constant.O_NONBLOCK", (uint32_t)(O_NONBLOCK), 2048u},
    {"constant.O_DIRECTORY", (uint32_t)(O_DIRECTORY), 65536u},
    {"constant.O_CLOEXEC", (uint32_t)(O_CLOEXEC), 524288u},
    {"constant.F_DUPFD", (uint32_t)(F_DUPFD), 0u},
    {"constant.F_GETFD", (uint32_t)(F_GETFD), 1u},
    {"constant.F_SETFD", (uint32_t)(F_SETFD), 2u},
    {"constant.F_GETFL", (uint32_t)(F_GETFL), 3u},
    {"constant.F_SETFL", (uint32_t)(F_SETFL), 4u},
    {"constant.F_DUPFD_CLOEXEC", (uint32_t)(F_DUPFD_CLOEXEC), 1030u},
    {"constant.FD_CLOEXEC", (uint32_t)(FD_CLOEXEC), 1u},
    {"constant.SEEK_SET", (uint32_t)(SEEK_SET), 0u},
    {"constant.SEEK_CUR", (uint32_t)(SEEK_CUR), 1u},
    {"constant.SEEK_END", (uint32_t)(SEEK_END), 2u},
    {"constant.S_IFMT", (uint32_t)(S_IFMT), 61440u},
    {"constant.S_IFREG", (uint32_t)(S_IFREG), 32768u},
    {"constant.S_IFDIR", (uint32_t)(S_IFDIR), 16384u},
    {"constant.S_IFCHR", (uint32_t)(S_IFCHR), 8192u},
    {"constant.PROT_NONE", (uint32_t)(PROT_NONE), 0u},
    {"constant.PROT_READ", (uint32_t)(PROT_READ), 1u},
    {"constant.PROT_WRITE", (uint32_t)(PROT_WRITE), 2u},
    {"constant.PROT_EXEC", (uint32_t)(PROT_EXEC), 4u},
    {"constant.MAP_SHARED", (uint32_t)(MAP_SHARED), 1u},
    {"constant.MAP_PRIVATE", (uint32_t)(MAP_PRIVATE), 2u},
    {"constant.MAP_FIXED", (uint32_t)(MAP_FIXED), 16u},
    {"constant.MAP_ANONYMOUS", (uint32_t)(MAP_ANONYMOUS), 32u},
    {"constant.MAP_FAILED", (uint32_t)(MAP_FAILED), 4294967295u},
    {"constant.CLOCK_REALTIME", (uint32_t)(CLOCK_REALTIME), 0u},
    {"constant.CLOCK_MONOTONIC", (uint32_t)(CLOCK_MONOTONIC), 1u},
    {"constant.CLOCK_PROCESS_CPUTIME_ID", (uint32_t)(CLOCK_PROCESS_CPUTIME_ID), 2u},
    {"constant.WNOHANG", (uint32_t)(WNOHANG), 1u},
    {"constant.CIUKI_SPAWN_NEW_GROUP", (uint32_t)(CIUKI_SPAWN_NEW_GROUP), 1u},
    {"constant.CIUKI_THREAD_DETACHED", (uint32_t)(CIUKI_THREAD_DETACHED), 1u},
    {"constant._SC_PAGESIZE", (uint32_t)(_SC_PAGESIZE), 1u},
    {"constant._SC_OPEN_MAX", (uint32_t)(_SC_OPEN_MAX), 2u},
    {"constant._SC_ARG_MAX", (uint32_t)(_SC_ARG_MAX), 3u},
    {"constant._SC_THREAD_KEYS_MAX", (uint32_t)(_SC_THREAD_KEYS_MAX), 4u},
    {"constant._SC_THREAD_STACK_MIN", (uint32_t)(_SC_THREAD_STACK_MIN), 5u},
    {"constant.CLOCKS_PER_SEC", (uint32_t)(CLOCKS_PER_SEC), 1000000u},
    {"constant.CIUKI_SC_PAGESIZE_VALUE", (uint32_t)(CIUKI_SC_PAGESIZE_VALUE), 4096u},
    {"constant.CIUKI_SC_OPEN_MAX_VALUE", (uint32_t)(CIUKI_SC_OPEN_MAX_VALUE), 128u},
    {"constant.CIUKI_SC_ARG_MAX_VALUE", (uint32_t)(CIUKI_SC_ARG_MAX_VALUE), 65536u},
    {"constant.CIUKI_SC_THREAD_KEYS_MAX_VALUE", (uint32_t)(CIUKI_SC_THREAD_KEYS_MAX_VALUE), 64u},
    {"constant.CIUKI_SC_THREAD_STACK_MIN_VALUE", (uint32_t)(CIUKI_SC_THREAD_STACK_MIN_VALUE), 65536u},
    {"constant.SIG_BLOCK", (uint32_t)(SIG_BLOCK), 0u},
    {"constant.SIG_UNBLOCK", (uint32_t)(SIG_UNBLOCK), 1u},
    {"constant.SIG_SETMASK", (uint32_t)(SIG_SETMASK), 2u},
    {"constant.SIG_DFL", (uint32_t)(SIG_DFL), 0u},
    {"constant.SIG_IGN", (uint32_t)(SIG_IGN), 1u},
    {"constant.SA_SIGINFO", (uint32_t)(SA_SIGINFO), 4u},
    {"constant.SIGINT", (uint32_t)(SIGINT), 2u},
    {"constant.SIGILL", (uint32_t)(SIGILL), 4u},
    {"constant.SIGABRT", (uint32_t)(SIGABRT), 6u},
    {"constant.SIGBUS", (uint32_t)(SIGBUS), 7u},
    {"constant.SIGFPE", (uint32_t)(SIGFPE), 8u},
    {"constant.SIGKILL", (uint32_t)(SIGKILL), 9u},
    {"constant.SIGUSR1", (uint32_t)(SIGUSR1), 10u},
    {"constant.SIGSEGV", (uint32_t)(SIGSEGV), 11u},
    {"constant.SIGUSR2", (uint32_t)(SIGUSR2), 12u},
    {"constant.SIGPIPE", (uint32_t)(SIGPIPE), 13u},
    {"constant.SIGTERM", (uint32_t)(SIGTERM), 15u},
    {"constant.SIGCHLD", (uint32_t)(SIGCHLD), 17u},
    {"constant.DT_DIR", (uint32_t)(DT_DIR), 4u},
    {"constant.DT_REG", (uint32_t)(DT_REG), 8u},
    {"constant.DT_CHR", (uint32_t)(DT_CHR), 2u},
    {"constant.DT_UNKNOWN", (uint32_t)(DT_UNKNOWN), 0u},
    {"constant.AT_PAGESZ", (uint32_t)(AT_PAGESZ), 6u},
    {"constant.AT_ENTRY", (uint32_t)(AT_ENTRY), 9u},
    {"constant.AT_CIUKI_TLS", (uint32_t)(AT_CIUKI_TLS), 1610612737u},
    {"constant.AT_CIUKI_TLS_SIZE", (uint32_t)(AT_CIUKI_TLS_SIZE), 1610612738u},
    {"constant.AT_CIUKI_ABI", (uint32_t)(AT_CIUKI_ABI), 1610612739u},
    {"constant.AT_NULL", (uint32_t)(AT_NULL), 0u},
    {"constant.CIUKI_PATH_MAX", (uint32_t)(CIUKI_PATH_MAX), 1040u},
    {"constant.CIUKI_NAME_MAX", (uint32_t)(CIUKI_NAME_MAX), 765u},
    {"constant.CIUKI_ARG_MAX", (uint32_t)(CIUKI_ARG_MAX), 65536u},
    {"constant.CIUKI_OPEN_MAX", (uint32_t)(CIUKI_OPEN_MAX), 128u},
    {"constant.CIUKI_PROCESS_MAX", (uint32_t)(CIUKI_PROCESS_MAX), 64u},
    {"constant.CIUKI_THREAD_MAX", (uint32_t)(CIUKI_THREAD_MAX), 256u},
    {"constant.CIUKI_PROCESS_THREAD_MAX", (uint32_t)(CIUKI_PROCESS_THREAD_MAX), 64u},
    {"constant.CIUKI_OPEN_DESCRIPTION_MAX", (uint32_t)(CIUKI_OPEN_DESCRIPTION_MAX), 1024u},
    {"constant.CIUKI_MAPPING_MAX", (uint32_t)(CIUKI_MAPPING_MAX), 256u},
    {"constant.CIUKI_IO_MAX", (uint32_t)(CIUKI_IO_MAX), 1048576u},
    {"constant.CIUKI_SURFACE_MAX", (uint32_t)(CIUKI_SURFACE_MAX), 16777216u},
    {"constant.CIUKI_MESSAGE_PAYLOAD_MAX", (uint32_t)(CIUKI_MESSAGE_PAYLOAD_MAX), 256u},
    {"constant.CIUKI_MESSAGE_FD_MAX", (uint32_t)(CIUKI_MESSAGE_FD_MAX), 4u},
    {"constant.CIUKI_CHANNEL_QUEUE_MAX", (uint32_t)(CIUKI_CHANNEL_QUEUE_MAX), 64u},
    {"constant.CIUKI_INPUT_QUEUE_MAX", (uint32_t)(CIUKI_INPUT_QUEUE_MAX), 256u},
    {"constant.CIUKI_INPUT_READ_MAX", (uint32_t)(CIUKI_INPUT_READ_MAX), 64u},
    {"constant.CIUKI_ARGV_MAX", (uint32_t)(CIUKI_ARGV_MAX), 256u},
    {"constant.CIUKI_ENVP_MAX", (uint32_t)(CIUKI_ENVP_MAX), 256u},
    {"constant.CIUKI_GETDENTS_MIN", (uint32_t)(CIUKI_GETDENTS_MIN), 792u},
    {"constant.CIUKI_GETDENTS_MAX", (uint32_t)(CIUKI_GETDENTS_MAX), 65536u},
    {"constant.CIUKI_PAGE_SIZE", (uint32_t)(CIUKI_PAGE_SIZE), 4096u},
    {"constant.CIUKI_TLS_SIZE", (uint32_t)(CIUKI_TLS_SIZE), 4096u},
    {"constant.CIUKI_TLS_SELECTOR", (uint32_t)(CIUKI_TLS_SELECTOR), 59u},
    {"constant.CIUKI_TLS_GDT_INDEX", (uint32_t)(CIUKI_TLS_GDT_INDEX), 7u},
    {"constant.CIUKI_THREAD_STACK_MIN", (uint32_t)(CIUKI_THREAD_STACK_MIN), 65536u},
    {"constant.CIUKI_THREAD_STACK_DEFAULT", (uint32_t)(CIUKI_THREAD_STACK_DEFAULT), 1048576u},
    {"constant.CIUKI_THREAD_STACK_MAX", (uint32_t)(CIUKI_THREAD_STACK_MAX), 4194304u},
    {"constant.CIUKI_THREAD_KEYS_MAX", (uint32_t)(CIUKI_THREAD_KEYS_MAX), 64u},
    {"constant.CIUKI_THREAD_DESTRUCTOR_ITERATIONS", (uint32_t)(CIUKI_THREAD_DESTRUCTOR_ITERATIONS), 4u},
    {"constant.CIUKI_ELF_PHDR_MAX", (uint32_t)(CIUKI_ELF_PHDR_MAX), 16u},
    {"constant.CIUKI_ELF_BYTES_MAX", (uint32_t)(CIUKI_ELF_BYTES_MAX), 33554432u},
    {"constant.CIUKI_IMAGE_BASE", (uint32_t)(CIUKI_IMAGE_BASE), 4194304u},
    {"constant.CIUKI_IMAGE_LIMIT", (uint32_t)(CIUKI_IMAGE_LIMIT), 268435456u},
    {"constant.CIUKI_HEAP_LIMIT", (uint32_t)(CIUKI_HEAP_LIMIT), 536870912u},
    {"constant.CIUKI_MMAP_BASE", (uint32_t)(CIUKI_MMAP_BASE), 536870912u},
    {"constant.CIUKI_MMAP_LIMIT", (uint32_t)(CIUKI_MMAP_LIMIT), 3217031168u},
    {"constant.CIUKI_MAIN_STACK_BASE", (uint32_t)(CIUKI_MAIN_STACK_BASE), 3220176896u},
    {"constant.CIUKI_MAIN_STACK_LIMIT", (uint32_t)(CIUKI_MAIN_STACK_LIMIT), 3221225472u},
    {"constant.CIUKI_MAIN_STACK_RESERVATION_BASE", (uint32_t)(CIUKI_MAIN_STACK_RESERVATION_BASE), 3217031168u},
    {"constant.CIUKI_MAIN_STACK_GUARD_BASE", (uint32_t)(CIUKI_MAIN_STACK_GUARD_BASE), 3220172800u},
    {"constant.CIUKI_INITIAL_EFLAGS", (uint32_t)(CIUKI_INITIAL_EFLAGS), 514u},
    {"constant.CIUKI_SYSCALL_ERROR_MAX", (uint32_t)(CIUKI_SYSCALL_ERROR_MAX), 4095u},
    {"constant.CIUKI_ID_MAX", (uint32_t)(CIUKI_ID_MAX), 2147483647u},
    {"constant.CIUKI_DEBUG_WRITE_MAX", (uint32_t)(CIUKI_DEBUG_WRITE_MAX), 240u},
    {"constant.CIUKI_PROBE_REPORT_MAX", (uint32_t)(CIUKI_PROBE_REPORT_MAX), 240u},
    {"constant.CIUKI_SLEEP_MS_MAX", (uint32_t)(CIUKI_SLEEP_MS_MAX), 60000u},
    {"constant.CIUKI_PROBE_QUERY_MAX", (uint32_t)(CIUKI_PROBE_QUERY_MAX), 4096u},
    {"constant.CIUKI_SURFACE_XRGB8888", (uint32_t)(CIUKI_SURFACE_XRGB8888), 1u},
    {"constant.CIUKI_SURFACE_DIMENSION_MAX", (uint32_t)(CIUKI_SURFACE_DIMENSION_MAX), 2048u},
    {"constant.CIUKI_SURFACE_PIXEL_BYTES", (uint32_t)(CIUKI_SURFACE_PIXEL_BYTES), 4u},
    {"constant.DONTWAIT", (uint32_t)(DONTWAIT), 1u},
    {"constant.CIUKI_INPUT_KEY", (uint32_t)(CIUKI_INPUT_KEY), 1u},
    {"constant.CIUKI_INPUT_TEXT", (uint32_t)(CIUKI_INPUT_TEXT), 2u},
    {"constant.CIUKI_INPUT_MOTION", (uint32_t)(CIUKI_INPUT_MOTION), 3u},
    {"constant.CIUKI_INPUT_BUTTON", (uint32_t)(CIUKI_INPUT_BUTTON), 4u},
    {"constant.CIUKI_INPUT_WHEEL", (uint32_t)(CIUKI_INPUT_WHEEL), 6u},
    /* sec-k07 */
    {"constant.CIUKI_INPUT_ATTENTION", (uint32_t)(CIUKI_INPUT_ATTENTION), 13u},
    {"constant.CIUKI_INPUT_HWHEEL", (uint32_t)(CIUKI_INPUT_HWHEEL), 14u},
    {"constant.CIUKI_INPUT_ABSOLUTE", (uint32_t)(CIUKI_INPUT_ABSOLUTE), 15u},
    {"constant.CIUKI_BUS_USB", (uint32_t)(CIUKI_BUS_USB), 3u},
    {"constant.CIUKI_INPUT_RESYNC", (uint32_t)(CIUKI_INPUT_RESYNC), 5u},
    {"constant.CIUKI_KEY_VALUE_UP", (uint32_t)(CIUKI_KEY_VALUE_UP), 0u},
    {"constant.CIUKI_KEY_VALUE_DOWN", (uint32_t)(CIUKI_KEY_VALUE_DOWN), 1u},
    {"constant.CIUKI_KEY_VALUE_REPEAT", (uint32_t)(CIUKI_KEY_VALUE_REPEAT), 2u},
    {"constant.CIUKI_BUTTON_LEFT", (uint32_t)(CIUKI_BUTTON_LEFT), 1u},
    {"constant.CIUKI_BUTTON_RIGHT", (uint32_t)(CIUKI_BUTTON_RIGHT), 2u},
    {"constant.CIUKI_BUTTON_MIDDLE", (uint32_t)(CIUKI_BUTTON_MIDDLE), 3u},
    {"constant.CIUKI_FP_FNSAVE", (uint32_t)(CIUKI_FP_FNSAVE), 1u},
    {"constant.SEGV_MAPERR", (uint32_t)(SEGV_MAPERR), 1u},
    {"constant.ILL_ILLOPC", (uint32_t)(ILL_ILLOPC), 1u},
    {"constant.BUS_ADRALN", (uint32_t)(BUS_ADRALN), 1u},
    {"constant.FPE_INTDIV", (uint32_t)(FPE_INTDIV), 1u},
    {"constant.SEGV_ACCERR", (uint32_t)(SEGV_ACCERR), 2u},
    {"constant.CIUKI_SI_X87", (uint32_t)(CIUKI_SI_X87), 7u},
    {"constant.CIUKI_PTHREAD_MUTEX_NORMAL", (uint32_t)(CIUKI_PTHREAD_MUTEX_NORMAL), 0u},
    {"constant.CIUKI_PTHREAD_MUTEX_RECURSIVE", (uint32_t)(CIUKI_PTHREAD_MUTEX_RECURSIVE), 1u},
    {"constant.CIUKI_KEY_ESCAPE", (uint32_t)(CIUKI_KEY_ESCAPE), 1u},
    {"constant.CIUKI_KEY_1", (uint32_t)(CIUKI_KEY_1), 2u},
    {"constant.CIUKI_KEY_2", (uint32_t)(CIUKI_KEY_2), 3u},
    {"constant.CIUKI_KEY_3", (uint32_t)(CIUKI_KEY_3), 4u},
    {"constant.CIUKI_KEY_4", (uint32_t)(CIUKI_KEY_4), 5u},
    {"constant.CIUKI_KEY_5", (uint32_t)(CIUKI_KEY_5), 6u},
    {"constant.CIUKI_KEY_6", (uint32_t)(CIUKI_KEY_6), 7u},
    {"constant.CIUKI_KEY_7", (uint32_t)(CIUKI_KEY_7), 8u},
    {"constant.CIUKI_KEY_8", (uint32_t)(CIUKI_KEY_8), 9u},
    {"constant.CIUKI_KEY_9", (uint32_t)(CIUKI_KEY_9), 10u},
    {"constant.CIUKI_KEY_0", (uint32_t)(CIUKI_KEY_0), 11u},
    {"constant.CIUKI_KEY_MINUS", (uint32_t)(CIUKI_KEY_MINUS), 12u},
    {"constant.CIUKI_KEY_EQUAL", (uint32_t)(CIUKI_KEY_EQUAL), 13u},
    {"constant.CIUKI_KEY_BACKSPACE", (uint32_t)(CIUKI_KEY_BACKSPACE), 14u},
    {"constant.CIUKI_KEY_TAB", (uint32_t)(CIUKI_KEY_TAB), 15u},
    {"constant.CIUKI_KEY_Q", (uint32_t)(CIUKI_KEY_Q), 16u},
    {"constant.CIUKI_KEY_W", (uint32_t)(CIUKI_KEY_W), 17u},
    {"constant.CIUKI_KEY_E", (uint32_t)(CIUKI_KEY_E), 18u},
    {"constant.CIUKI_KEY_R", (uint32_t)(CIUKI_KEY_R), 19u},
    {"constant.CIUKI_KEY_T", (uint32_t)(CIUKI_KEY_T), 20u},
    {"constant.CIUKI_KEY_Y", (uint32_t)(CIUKI_KEY_Y), 21u},
    {"constant.CIUKI_KEY_U", (uint32_t)(CIUKI_KEY_U), 22u},
    {"constant.CIUKI_KEY_I", (uint32_t)(CIUKI_KEY_I), 23u},
    {"constant.CIUKI_KEY_O", (uint32_t)(CIUKI_KEY_O), 24u},
    {"constant.CIUKI_KEY_P", (uint32_t)(CIUKI_KEY_P), 25u},
    {"constant.CIUKI_KEY_LEFTBRACKET", (uint32_t)(CIUKI_KEY_LEFTBRACKET), 26u},
    {"constant.CIUKI_KEY_RIGHTBRACKET", (uint32_t)(CIUKI_KEY_RIGHTBRACKET), 27u},
    {"constant.CIUKI_KEY_ENTER", (uint32_t)(CIUKI_KEY_ENTER), 28u},
    {"constant.CIUKI_KEY_LEFTCTRL", (uint32_t)(CIUKI_KEY_LEFTCTRL), 29u},
    {"constant.CIUKI_KEY_A", (uint32_t)(CIUKI_KEY_A), 30u},
    {"constant.CIUKI_KEY_S", (uint32_t)(CIUKI_KEY_S), 31u},
    {"constant.CIUKI_KEY_D", (uint32_t)(CIUKI_KEY_D), 32u},
    {"constant.CIUKI_KEY_F", (uint32_t)(CIUKI_KEY_F), 33u},
    {"constant.CIUKI_KEY_G", (uint32_t)(CIUKI_KEY_G), 34u},
    {"constant.CIUKI_KEY_H", (uint32_t)(CIUKI_KEY_H), 35u},
    {"constant.CIUKI_KEY_J", (uint32_t)(CIUKI_KEY_J), 36u},
    {"constant.CIUKI_KEY_K", (uint32_t)(CIUKI_KEY_K), 37u},
    {"constant.CIUKI_KEY_L", (uint32_t)(CIUKI_KEY_L), 38u},
    {"constant.CIUKI_KEY_SEMICOLON", (uint32_t)(CIUKI_KEY_SEMICOLON), 39u},
    {"constant.CIUKI_KEY_APOSTROPHE", (uint32_t)(CIUKI_KEY_APOSTROPHE), 40u},
    {"constant.CIUKI_KEY_GRAVE", (uint32_t)(CIUKI_KEY_GRAVE), 41u},
    {"constant.CIUKI_KEY_LEFTSHIFT", (uint32_t)(CIUKI_KEY_LEFTSHIFT), 42u},
    {"constant.CIUKI_KEY_BACKSLASH", (uint32_t)(CIUKI_KEY_BACKSLASH), 43u},
    {"constant.CIUKI_KEY_Z", (uint32_t)(CIUKI_KEY_Z), 44u},
    {"constant.CIUKI_KEY_X", (uint32_t)(CIUKI_KEY_X), 45u},
    {"constant.CIUKI_KEY_C", (uint32_t)(CIUKI_KEY_C), 46u},
    {"constant.CIUKI_KEY_V", (uint32_t)(CIUKI_KEY_V), 47u},
    {"constant.CIUKI_KEY_B", (uint32_t)(CIUKI_KEY_B), 48u},
    {"constant.CIUKI_KEY_N", (uint32_t)(CIUKI_KEY_N), 49u},
    {"constant.CIUKI_KEY_M", (uint32_t)(CIUKI_KEY_M), 50u},
    {"constant.CIUKI_KEY_COMMA", (uint32_t)(CIUKI_KEY_COMMA), 51u},
    {"constant.CIUKI_KEY_PERIOD", (uint32_t)(CIUKI_KEY_PERIOD), 52u},
    {"constant.CIUKI_KEY_SLASH", (uint32_t)(CIUKI_KEY_SLASH), 53u},
    {"constant.CIUKI_KEY_RIGHTSHIFT", (uint32_t)(CIUKI_KEY_RIGHTSHIFT), 54u},
    {"constant.CIUKI_KEY_KP_MULTIPLY", (uint32_t)(CIUKI_KEY_KP_MULTIPLY), 55u},
    {"constant.CIUKI_KEY_LEFTALT", (uint32_t)(CIUKI_KEY_LEFTALT), 56u},
    {"constant.CIUKI_KEY_SPACE", (uint32_t)(CIUKI_KEY_SPACE), 57u},
    {"constant.CIUKI_KEY_CAPSLOCK", (uint32_t)(CIUKI_KEY_CAPSLOCK), 58u},
    {"constant.CIUKI_KEY_F1", (uint32_t)(CIUKI_KEY_F1), 59u},
    {"constant.CIUKI_KEY_F2", (uint32_t)(CIUKI_KEY_F2), 60u},
    {"constant.CIUKI_KEY_F3", (uint32_t)(CIUKI_KEY_F3), 61u},
    {"constant.CIUKI_KEY_F4", (uint32_t)(CIUKI_KEY_F4), 62u},
    {"constant.CIUKI_KEY_F5", (uint32_t)(CIUKI_KEY_F5), 63u},
    {"constant.CIUKI_KEY_F6", (uint32_t)(CIUKI_KEY_F6), 64u},
    {"constant.CIUKI_KEY_F7", (uint32_t)(CIUKI_KEY_F7), 65u},
    {"constant.CIUKI_KEY_F8", (uint32_t)(CIUKI_KEY_F8), 66u},
    {"constant.CIUKI_KEY_F9", (uint32_t)(CIUKI_KEY_F9), 67u},
    {"constant.CIUKI_KEY_F10", (uint32_t)(CIUKI_KEY_F10), 68u},
    {"constant.CIUKI_KEY_NUMLOCK", (uint32_t)(CIUKI_KEY_NUMLOCK), 69u},
    {"constant.CIUKI_KEY_SCROLLLOCK", (uint32_t)(CIUKI_KEY_SCROLLLOCK), 70u},
    {"constant.CIUKI_KEY_KP_7", (uint32_t)(CIUKI_KEY_KP_7), 71u},
    {"constant.CIUKI_KEY_KP_8", (uint32_t)(CIUKI_KEY_KP_8), 72u},
    {"constant.CIUKI_KEY_KP_9", (uint32_t)(CIUKI_KEY_KP_9), 73u},
    {"constant.CIUKI_KEY_KP_MINUS", (uint32_t)(CIUKI_KEY_KP_MINUS), 74u},
    {"constant.CIUKI_KEY_KP_4", (uint32_t)(CIUKI_KEY_KP_4), 75u},
    {"constant.CIUKI_KEY_KP_5", (uint32_t)(CIUKI_KEY_KP_5), 76u},
    {"constant.CIUKI_KEY_KP_6", (uint32_t)(CIUKI_KEY_KP_6), 77u},
    {"constant.CIUKI_KEY_KP_PLUS", (uint32_t)(CIUKI_KEY_KP_PLUS), 78u},
    {"constant.CIUKI_KEY_KP_1", (uint32_t)(CIUKI_KEY_KP_1), 79u},
    {"constant.CIUKI_KEY_KP_2", (uint32_t)(CIUKI_KEY_KP_2), 80u},
    {"constant.CIUKI_KEY_KP_3", (uint32_t)(CIUKI_KEY_KP_3), 81u},
    {"constant.CIUKI_KEY_KP_0", (uint32_t)(CIUKI_KEY_KP_0), 82u},
    {"constant.CIUKI_KEY_KP_PERIOD", (uint32_t)(CIUKI_KEY_KP_PERIOD), 83u},
    {"constant.CIUKI_KEY_102ND", (uint32_t)(CIUKI_KEY_102ND), 86u},
    {"constant.CIUKI_KEY_F11", (uint32_t)(CIUKI_KEY_F11), 87u},
    {"constant.CIUKI_KEY_F12", (uint32_t)(CIUKI_KEY_F12), 88u},
    {"constant.CIUKI_KEY_KP_ENTER", (uint32_t)(CIUKI_KEY_KP_ENTER), 284u},
    {"constant.CIUKI_KEY_RIGHTCTRL", (uint32_t)(CIUKI_KEY_RIGHTCTRL), 285u},
    {"constant.CIUKI_KEY_KP_DIVIDE", (uint32_t)(CIUKI_KEY_KP_DIVIDE), 309u},
    {"constant.CIUKI_KEY_PRINTSCREEN", (uint32_t)(CIUKI_KEY_PRINTSCREEN), 311u},
    {"constant.CIUKI_KEY_RIGHTALT", (uint32_t)(CIUKI_KEY_RIGHTALT), 312u},
    {"constant.CIUKI_KEY_HOME", (uint32_t)(CIUKI_KEY_HOME), 327u},
    {"constant.CIUKI_KEY_UP", (uint32_t)(CIUKI_KEY_UP), 328u},
    {"constant.CIUKI_KEY_PAGEUP", (uint32_t)(CIUKI_KEY_PAGEUP), 329u},
    {"constant.CIUKI_KEY_LEFT", (uint32_t)(CIUKI_KEY_LEFT), 331u},
    {"constant.CIUKI_KEY_RIGHT", (uint32_t)(CIUKI_KEY_RIGHT), 333u},
    {"constant.CIUKI_KEY_END", (uint32_t)(CIUKI_KEY_END), 335u},
    {"constant.CIUKI_KEY_DOWN", (uint32_t)(CIUKI_KEY_DOWN), 336u},
    {"constant.CIUKI_KEY_PAGEDOWN", (uint32_t)(CIUKI_KEY_PAGEDOWN), 337u},
    {"constant.CIUKI_KEY_INSERT", (uint32_t)(CIUKI_KEY_INSERT), 338u},
    {"constant.CIUKI_KEY_DELETE", (uint32_t)(CIUKI_KEY_DELETE), 339u},
    {"constant.CIUKI_KEY_LEFTMETA", (uint32_t)(CIUKI_KEY_LEFTMETA), 347u},
    {"constant.CIUKI_KEY_RIGHTMETA", (uint32_t)(CIUKI_KEY_RIGHTMETA), 348u},
    {"constant.CIUKI_KEY_MENU", (uint32_t)(CIUKI_KEY_MENU), 349u},
    {"constant.CIUKI_KEY_PAUSE", (uint32_t)(CIUKI_KEY_PAUSE), 512u},
    {"constant.CIUKI_KEY_E0", (uint32_t)(CIUKI_KEY_E0), 256u},
    {"constant.CIUKI_REG_GS", (uint32_t)(CIUKI_REG_GS), 0u},
    {"constant.CIUKI_REG_FS", (uint32_t)(CIUKI_REG_FS), 1u},
    {"constant.CIUKI_REG_ES", (uint32_t)(CIUKI_REG_ES), 2u},
    {"constant.CIUKI_REG_DS", (uint32_t)(CIUKI_REG_DS), 3u},
    {"constant.CIUKI_REG_EDI", (uint32_t)(CIUKI_REG_EDI), 4u},
    {"constant.CIUKI_REG_ESI", (uint32_t)(CIUKI_REG_ESI), 5u},
    {"constant.CIUKI_REG_EBP", (uint32_t)(CIUKI_REG_EBP), 6u},
    {"constant.CIUKI_REG_ESP", (uint32_t)(CIUKI_REG_ESP), 7u},
    {"constant.CIUKI_REG_EBX", (uint32_t)(CIUKI_REG_EBX), 8u},
    {"constant.CIUKI_REG_EDX", (uint32_t)(CIUKI_REG_EDX), 9u},
    {"constant.CIUKI_REG_ECX", (uint32_t)(CIUKI_REG_ECX), 10u},
    {"constant.CIUKI_REG_EAX", (uint32_t)(CIUKI_REG_EAX), 11u},
    {"constant.CIUKI_REG_VECTOR", (uint32_t)(CIUKI_REG_VECTOR), 12u},
    {"constant.CIUKI_REG_ERROR", (uint32_t)(CIUKI_REG_ERROR), 13u},
    {"constant.CIUKI_REG_EIP", (uint32_t)(CIUKI_REG_EIP), 14u},
    {"constant.CIUKI_REG_CS", (uint32_t)(CIUKI_REG_CS), 15u},
    {"constant.CIUKI_REG_EFLAGS", (uint32_t)(CIUKI_REG_EFLAGS), 16u},
    {"constant.CIUKI_REG_USER_ESP", (uint32_t)(CIUKI_REG_USER_ESP), 17u},
    {"constant.CIUKI_REG_SS", (uint32_t)(CIUKI_REG_SS), 18u},
    {"constant.CIUKI_PTHREAD_ONCE_INIT", (uint32_t)(CIUKI_PTHREAD_ONCE_INIT), 0u},
    {"constant.CIUKI_SYS_EXIT", (uint32_t)(CIUKI_SYS_EXIT), 0u},
    {"constant.CIUKI_SYS_YIELD", (uint32_t)(CIUKI_SYS_YIELD), 1u},
    {"constant.CIUKI_SYS_DEBUG_WRITE", (uint32_t)(CIUKI_SYS_DEBUG_WRITE), 2u},
    {"constant.CIUKI_SYS_PROBE_REPORT", (uint32_t)(CIUKI_SYS_PROBE_REPORT), 3u},
    {"constant.CIUKI_SYS_SLEEP_MS", (uint32_t)(CIUKI_SYS_SLEEP_MS), 4u},
    {"constant.CIUKI_SYS_PROBE_QUERY", (uint32_t)(CIUKI_SYS_PROBE_QUERY), 5u},
    {"constant.CIUKI_SYS_RESERVED_6", (uint32_t)(CIUKI_SYS_RESERVED_6), 6u},
    {"constant.CIUKI_SYS_RESERVED_7", (uint32_t)(CIUKI_SYS_RESERVED_7), 7u},
    {"constant.CIUKI_SYS_RESERVED_8", (uint32_t)(CIUKI_SYS_RESERVED_8), 8u},
    {"constant.CIUKI_SYS_RESERVED_9", (uint32_t)(CIUKI_SYS_RESERVED_9), 9u},
    {"constant.CIUKI_SYS_RESERVED_10", (uint32_t)(CIUKI_SYS_RESERVED_10), 10u},
    {"constant.CIUKI_SYS_RESERVED_11", (uint32_t)(CIUKI_SYS_RESERVED_11), 11u},
    {"constant.CIUKI_SYS_RESERVED_12", (uint32_t)(CIUKI_SYS_RESERVED_12), 12u},
    {"constant.CIUKI_SYS_RESERVED_13", (uint32_t)(CIUKI_SYS_RESERVED_13), 13u},
    {"constant.CIUKI_SYS_RESERVED_14", (uint32_t)(CIUKI_SYS_RESERVED_14), 14u},
    {"constant.CIUKI_SYS_RESERVED_15", (uint32_t)(CIUKI_SYS_RESERVED_15), 15u},
    {"constant.CIUKI_SYS_SPAWN", (uint32_t)(CIUKI_SYS_SPAWN), 16u},
    {"constant.CIUKI_SYS_WAITPID", (uint32_t)(CIUKI_SYS_WAITPID), 17u},
    {"constant.CIUKI_SYS_GETPID", (uint32_t)(CIUKI_SYS_GETPID), 18u},
    {"constant.CIUKI_SYS_GETPPID", (uint32_t)(CIUKI_SYS_GETPPID), 19u},
    {"constant.CIUKI_SYS_THREAD_CREATE", (uint32_t)(CIUKI_SYS_THREAD_CREATE), 20u},
    {"constant.CIUKI_SYS_THREAD_EXIT", (uint32_t)(CIUKI_SYS_THREAD_EXIT), 21u},
    {"constant.CIUKI_SYS_TLS_SET", (uint32_t)(CIUKI_SYS_TLS_SET), 22u},
    {"constant.CIUKI_SYS_WAIT_WORD", (uint32_t)(CIUKI_SYS_WAIT_WORD), 23u},
    {"constant.CIUKI_SYS_WAKE_WORD", (uint32_t)(CIUKI_SYS_WAKE_WORD), 24u},
    {"constant.CIUKI_SYS_MMAP", (uint32_t)(CIUKI_SYS_MMAP), 25u},
    {"constant.CIUKI_SYS_MUNMAP", (uint32_t)(CIUKI_SYS_MUNMAP), 26u},
    {"constant.CIUKI_SYS_MPROTECT", (uint32_t)(CIUKI_SYS_MPROTECT), 27u},
    {"constant.CIUKI_SYS_BRK", (uint32_t)(CIUKI_SYS_BRK), 28u},
    {"constant.CIUKI_SYS_OPEN", (uint32_t)(CIUKI_SYS_OPEN), 29u},
    {"constant.CIUKI_SYS_READ", (uint32_t)(CIUKI_SYS_READ), 30u},
    {"constant.CIUKI_SYS_WRITE", (uint32_t)(CIUKI_SYS_WRITE), 31u},
    {"constant.CIUKI_SYS_PREAD", (uint32_t)(CIUKI_SYS_PREAD), 32u},
    {"constant.CIUKI_SYS_PWRITE", (uint32_t)(CIUKI_SYS_PWRITE), 33u},
    {"constant.CIUKI_SYS_LSEEK64", (uint32_t)(CIUKI_SYS_LSEEK64), 34u},
    {"constant.CIUKI_SYS_CLOSE", (uint32_t)(CIUKI_SYS_CLOSE), 35u},
    {"constant.CIUKI_SOCKOPT_CLOSE_WAIT_UDP", CIUKI_SOCKOPT_CLOSE_WAIT_UDP, 2u},
    {"constant.CIUKI_SYS_FSTAT", (uint32_t)(CIUKI_SYS_FSTAT), 36u},
    {"constant.CIUKI_SYS_STAT", (uint32_t)(CIUKI_SYS_STAT), 37u},
    {"constant.CIUKI_SYS_GETDENTS", (uint32_t)(CIUKI_SYS_GETDENTS), 38u},
    {"constant.CIUKI_SYS_MKDIR", (uint32_t)(CIUKI_SYS_MKDIR), 39u},
    {"constant.CIUKI_SYS_RMDIR", (uint32_t)(CIUKI_SYS_RMDIR), 40u},
    {"constant.CIUKI_SYS_RENAME", (uint32_t)(CIUKI_SYS_RENAME), 41u},
    {"constant.CIUKI_SYS_UNLINK", (uint32_t)(CIUKI_SYS_UNLINK), 42u},
    {"constant.CIUKI_SYS_DUP", (uint32_t)(CIUKI_SYS_DUP), 43u},
    {"constant.CIUKI_SYS_DUP2", (uint32_t)(CIUKI_SYS_DUP2), 44u},
    {"constant.CIUKI_SYS_FCNTL", (uint32_t)(CIUKI_SYS_FCNTL), 45u},
    {"constant.CIUKI_SYS_FSYNC", (uint32_t)(CIUKI_SYS_FSYNC), 46u},
    {"constant.CIUKI_SYS_FTRUNCATE", (uint32_t)(CIUKI_SYS_FTRUNCATE), 47u},
    {"constant.CIUKI_SYS_GETCWD", (uint32_t)(CIUKI_SYS_GETCWD), 48u},
    {"constant.CIUKI_SYS_CHDIR", (uint32_t)(CIUKI_SYS_CHDIR), 49u},
    {"constant.CIUKI_SYS_CLOCK_GETTIME", (uint32_t)(CIUKI_SYS_CLOCK_GETTIME), 50u},
    {"constant.CIUKI_SYS_NANOSLEEP", (uint32_t)(CIUKI_SYS_NANOSLEEP), 51u},
    {"constant.CIUKI_SYS_SIGACTION", (uint32_t)(CIUKI_SYS_SIGACTION), 52u},
    {"constant.CIUKI_SYS_SIGPROCMASK", (uint32_t)(CIUKI_SYS_SIGPROCMASK), 53u},
    {"constant.CIUKI_SYS_KILL", (uint32_t)(CIUKI_SYS_KILL), 54u},
    {"constant.CIUKI_SYS_SIGRETURN", (uint32_t)(CIUKI_SYS_SIGRETURN), 55u},
    {"constant.CIUKI_SYS_UNAME", (uint32_t)(CIUKI_SYS_UNAME), 56u},
    {"constant.CIUKI_SYS_SURFACE_CREATE", (uint32_t)(CIUKI_SYS_SURFACE_CREATE), 57u},
    {"constant.CIUKI_SYS_SURFACE_MAP", (uint32_t)(CIUKI_SYS_SURFACE_MAP), 58u},
    {"constant.CIUKI_SYS_SURFACE_INFO", (uint32_t)(CIUKI_SYS_SURFACE_INFO), 59u},
    {"constant.CIUKI_SYS_PRESENT", (uint32_t)(CIUKI_SYS_PRESENT), 60u},
    {"constant.CIUKI_SYS_INPUT_READ", (uint32_t)(CIUKI_SYS_INPUT_READ), 61u},
    {"constant.CIUKI_SYS_CHANNEL_PAIR", (uint32_t)(CIUKI_SYS_CHANNEL_PAIR), 62u},
    {"constant.CIUKI_SYS_CHANNEL_SEND", (uint32_t)(CIUKI_SYS_CHANNEL_SEND), 63u},
    {"constant.CIUKI_SYS_CHANNEL_RECV", (uint32_t)(CIUKI_SYS_CHANNEL_RECV), 64u},
    {"constant.CIUKI_SYS_THREAD_JOIN", (uint32_t)(CIUKI_SYS_THREAD_JOIN), 65u},
    {"constant.CIUKI_SYS_THREAD_DETACH", (uint32_t)(CIUKI_SYS_THREAD_DETACH), 66u},
    {"constant.CIUKI_SYS_DISPLAY_INFO", (uint32_t)(CIUKI_SYS_DISPLAY_INFO), 67u},
    {"constant.CIUKI_SYS_THREAD_KILL", (uint32_t)(CIUKI_SYS_THREAD_KILL), 68u},
    {"sizeof.ciuki_size_t", (uint32_t)(sizeof(ciuki_size_t)), 4u},
    {"sizeof.ciuki_uintptr_t", (uint32_t)(sizeof(ciuki_uintptr_t)), 4u},
    {"sizeof.ciuki_ssize_t", (uint32_t)(sizeof(ciuki_ssize_t)), 4u},
    {"sizeof.ciuki_ptrdiff_t", (uint32_t)(sizeof(ciuki_ptrdiff_t)), 4u},
    {"sizeof.ciuki_pid_t", (uint32_t)(sizeof(ciuki_pid_t)), 4u},
    {"sizeof.ciuki_off_t", (uint32_t)(sizeof(ciuki_off_t)), 8u},
    {"sizeof.ciuki_time_t", (uint32_t)(sizeof(ciuki_time_t)), 8u},
    {"sizeof.ciuki_clock_t", (uint32_t)(sizeof(ciuki_clock_t)), 8u},
    {"sizeof.ciuki_ino_t", (uint32_t)(sizeof(ciuki_ino_t)), 8u},
    {"sizeof.ciuki_mode_t", (uint32_t)(sizeof(ciuki_mode_t)), 4u},
    {"sizeof.ciuki_nlink_t", (uint32_t)(sizeof(ciuki_nlink_t)), 4u},
    {"sizeof.ciuki_uid_t", (uint32_t)(sizeof(ciuki_uid_t)), 4u},
    {"sizeof.ciuki_gid_t", (uint32_t)(sizeof(ciuki_gid_t)), 4u},
    {"sizeof.ciuki_dev_t", (uint32_t)(sizeof(ciuki_dev_t)), 4u},
    {"sizeof.ciuki_blksize_t", (uint32_t)(sizeof(ciuki_blksize_t)), 4u},
    {"sizeof.ciuki_blkcnt_t", (uint32_t)(sizeof(ciuki_blkcnt_t)), 8u},
    {"sizeof.ciuki_pthread_t", (uint32_t)(sizeof(ciuki_pthread_t)), 4u},
    {"sizeof.ciuki_sigset_t", (uint32_t)(sizeof(ciuki_sigset_t)), 8u},
    {"sizeof.ciuki_pthread_mutex_t", (uint32_t)(sizeof(ciuki_pthread_mutex_t)), 32u},
    {"sizeof.ciuki_pthread_cond_t", (uint32_t)(sizeof(ciuki_pthread_cond_t)), 16u},
    {"sizeof.ciuki_pthread_attr_t", (uint32_t)(sizeof(ciuki_pthread_attr_t)), 16u},
    {"sizeof.ciuki_pthread_mutexattr_t", (uint32_t)(sizeof(ciuki_pthread_mutexattr_t)), 8u},
    {"sizeof.ciuki_pthread_condattr_t", (uint32_t)(sizeof(ciuki_pthread_condattr_t)), 8u},
    {"sizeof.ciuki_pthread_once_t", (uint32_t)(sizeof(ciuki_pthread_once_t)), 4u},
    {"sizeof.ciuki_timespec", (uint32_t)(sizeof(struct ciuki_timespec)), 16u},
    {"alignof.ciuki_timespec", (uint32_t)(_Alignof(struct ciuki_timespec)), 4u},
    {"offsetof.ciuki_timespec.tv_sec", (uint32_t)(__builtin_offsetof(struct ciuki_timespec, tv_sec)), 0u},
    {"offsetof.ciuki_timespec.tv_nsec", (uint32_t)(__builtin_offsetof(struct ciuki_timespec, tv_nsec)), 8u},
    {"offsetof.ciuki_timespec.reserved", (uint32_t)(__builtin_offsetof(struct ciuki_timespec, reserved)), 12u},
    {"sizeof.ciuki_timeval", (uint32_t)(sizeof(struct ciuki_timeval)), 16u},
    {"alignof.ciuki_timeval", (uint32_t)(_Alignof(struct ciuki_timeval)), 4u},
    {"offsetof.ciuki_timeval.tv_sec", (uint32_t)(__builtin_offsetof(struct ciuki_timeval, tv_sec)), 0u},
    {"offsetof.ciuki_timeval.tv_usec", (uint32_t)(__builtin_offsetof(struct ciuki_timeval, tv_usec)), 8u},
    {"offsetof.ciuki_timeval.reserved", (uint32_t)(__builtin_offsetof(struct ciuki_timeval, reserved)), 12u},
    {"sizeof.ciuki_stat", (uint32_t)(sizeof(struct ciuki_stat)), 104u},
    {"alignof.ciuki_stat", (uint32_t)(_Alignof(struct ciuki_stat)), 4u},
    {"offsetof.ciuki_stat.st_dev", (uint32_t)(__builtin_offsetof(struct ciuki_stat, st_dev)), 0u},
    {"offsetof.ciuki_stat.st_mode", (uint32_t)(__builtin_offsetof(struct ciuki_stat, st_mode)), 4u},
    {"offsetof.ciuki_stat.st_ino", (uint32_t)(__builtin_offsetof(struct ciuki_stat, st_ino)), 8u},
    {"offsetof.ciuki_stat.st_nlink", (uint32_t)(__builtin_offsetof(struct ciuki_stat, st_nlink)), 16u},
    {"offsetof.ciuki_stat.st_uid", (uint32_t)(__builtin_offsetof(struct ciuki_stat, st_uid)), 20u},
    {"offsetof.ciuki_stat.st_gid", (uint32_t)(__builtin_offsetof(struct ciuki_stat, st_gid)), 24u},
    {"offsetof.ciuki_stat.st_rdev", (uint32_t)(__builtin_offsetof(struct ciuki_stat, st_rdev)), 28u},
    {"offsetof.ciuki_stat.st_size", (uint32_t)(__builtin_offsetof(struct ciuki_stat, st_size)), 32u},
    {"offsetof.ciuki_stat.st_blksize", (uint32_t)(__builtin_offsetof(struct ciuki_stat, st_blksize)), 40u},
    {"offsetof.ciuki_stat.reserved", (uint32_t)(__builtin_offsetof(struct ciuki_stat, reserved)), 44u},
    {"offsetof.ciuki_stat.st_blocks", (uint32_t)(__builtin_offsetof(struct ciuki_stat, st_blocks)), 48u},
    {"offsetof.ciuki_stat.st_atim", (uint32_t)(__builtin_offsetof(struct ciuki_stat, st_atim)), 56u},
    {"offsetof.ciuki_stat.st_mtim", (uint32_t)(__builtin_offsetof(struct ciuki_stat, st_mtim)), 72u},
    {"offsetof.ciuki_stat.st_ctim", (uint32_t)(__builtin_offsetof(struct ciuki_stat, st_ctim)), 88u},
    {"sizeof.ciuki_dirent", (uint32_t)(sizeof(struct ciuki_dirent)), 808u},
    {"alignof.ciuki_dirent", (uint32_t)(_Alignof(struct ciuki_dirent)), 4u},
    {"offsetof.ciuki_dirent.d_ino", (uint32_t)(__builtin_offsetof(struct ciuki_dirent, d_ino)), 0u},
    {"offsetof.ciuki_dirent.d_off", (uint32_t)(__builtin_offsetof(struct ciuki_dirent, d_off)), 8u},
    {"offsetof.ciuki_dirent.d_reclen", (uint32_t)(__builtin_offsetof(struct ciuki_dirent, d_reclen)), 16u},
    {"offsetof.ciuki_dirent.d_namlen", (uint32_t)(__builtin_offsetof(struct ciuki_dirent, d_namlen)), 18u},
    {"offsetof.ciuki_dirent.d_type", (uint32_t)(__builtin_offsetof(struct ciuki_dirent, d_type)), 20u},
    {"constant.CIUKI_DIRENT_VIEW", CIUKI_DIRENT_VIEW, 1u},
    {"constant.CIUKI_DIRENT_COMPRESSED", CIUKI_DIRENT_COMPRESSED, 2u},
    {"constant.CIUKI_DIRENT_ENCRYPTED", CIUKI_DIRENT_ENCRYPTED, 4u},
    {"constant.CIUKI_DIRENT_REPARSE", CIUKI_DIRENT_REPARSE, 8u},
    {"constant.CIUKI_FILE_ATTRIBUTE_REPARSE_POINT", CIUKI_FILE_ATTRIBUTE_REPARSE_POINT, 0x400u},
    {"constant.CIUKI_FILE_INFO_NAMESPACE_VIEW", CIUKI_FILE_INFO_NAMESPACE_VIEW, 4u},
    {"constant.CIUKI_FILE_INFO_COMPRESSIBLE", CIUKI_FILE_INFO_COMPRESSIBLE, 8u},
    {"constant.CIUKI_SECURITY_LINK_SSH_PROFILE", CIUKI_SECURITY_LINK_SSH_PROFILE, 1u},
    {"offsetof.ciuki_dirent.d_flags", (uint32_t)(__builtin_offsetof(struct ciuki_dirent, d_flags)), 22u},
    {"offsetof.ciuki_dirent.reserved", (uint32_t)(__builtin_offsetof(struct ciuki_dirent, reserved)), 23u},
    {"offsetof.ciuki_dirent.d_name", (uint32_t)(__builtin_offsetof(struct ciuki_dirent, d_name)), 24u},
    {"offsetof.ciuki_dirent.d_size", (uint32_t)(__builtin_offsetof(struct ciuki_dirent, d_size)), 792u},
    {"offsetof.ciuki_dirent.d_mtime", (uint32_t)(__builtin_offsetof(struct ciuki_dirent, d_mtime)), 800u},
    {"sizeof.ciuki_spawn_fd", (uint32_t)(sizeof(struct ciuki_spawn_fd)), 8u},
    {"alignof.ciuki_spawn_fd", (uint32_t)(_Alignof(struct ciuki_spawn_fd)), 4u},
    {"offsetof.ciuki_spawn_fd.source", (uint32_t)(__builtin_offsetof(struct ciuki_spawn_fd, source)), 0u},
    {"offsetof.ciuki_spawn_fd.target", (uint32_t)(__builtin_offsetof(struct ciuki_spawn_fd, target)), 4u},
    {"constant.CIUKI_DOSVM_SESSION", CIUKI_DOSVM_SESSION, 26u},
    {"constant.CIUKI_DOSVM_PRIVATE_FILE", CIUKI_DOSVM_PRIVATE_FILE, 27u},
    {"constant.CIUKI_DOSVM_PRIVATE_ENTRY", CIUKI_DOSVM_PRIVATE_ENTRY, 28u},
    {"constant.CIUKI_DOSVM_PRIVATE_STAT", CIUKI_DOSVM_PRIVATE_STAT, 4294967295u},
    {"sizeof.ciuki_dosvm_private_entry", sizeof(struct ciuki_dosvm_private_entry), 184u},
    {"alignof.ciuki_dosvm_private_entry", _Alignof(struct ciuki_dosvm_private_entry), 4u},
    {"offsetof.ciuki_dosvm_private_entry.version", __builtin_offsetof(struct ciuki_dosvm_private_entry, version), 0u},
    {"offsetof.ciuki_dosvm_private_entry.size", __builtin_offsetof(struct ciuki_dosvm_private_entry, size), 4u},
    {"offsetof.ciuki_dosvm_private_entry.cursor", __builtin_offsetof(struct ciuki_dosvm_private_entry, cursor), 8u},
    {"offsetof.ciuki_dosvm_private_entry.attributes", __builtin_offsetof(struct ciuki_dosvm_private_entry, attributes), 12u},
    {"offsetof.ciuki_dosvm_private_entry.file_size", __builtin_offsetof(struct ciuki_dosvm_private_entry, file_size), 16u},
    {"offsetof.ciuki_dosvm_private_entry.cluster_bytes", __builtin_offsetof(struct ciuki_dosvm_private_entry, cluster_bytes), 20u},
    {"offsetof.ciuki_dosvm_private_entry.first", __builtin_offsetof(struct ciuki_dosvm_private_entry, first), 24u},
    {"offsetof.ciuki_dosvm_private_entry.create_date", __builtin_offsetof(struct ciuki_dosvm_private_entry, create_date), 28u},
    {"offsetof.ciuki_dosvm_private_entry.create_time", __builtin_offsetof(struct ciuki_dosvm_private_entry, create_time), 30u},
    {"offsetof.ciuki_dosvm_private_entry.access_date", __builtin_offsetof(struct ciuki_dosvm_private_entry, access_date), 32u},
    {"offsetof.ciuki_dosvm_private_entry.write_date", __builtin_offsetof(struct ciuki_dosvm_private_entry, write_date), 34u},
    {"offsetof.ciuki_dosvm_private_entry.write_time", __builtin_offsetof(struct ciuki_dosvm_private_entry, write_time), 36u},
    {"offsetof.ciuki_dosvm_private_entry.create_tenths", __builtin_offsetof(struct ciuki_dosvm_private_entry, create_tenths), 38u},
    {"offsetof.ciuki_dosvm_private_entry.reserved", __builtin_offsetof(struct ciuki_dosvm_private_entry, reserved), 39u},
    {"offsetof.ciuki_dosvm_private_entry.name", __builtin_offsetof(struct ciuki_dosvm_private_entry, name), 40u},
    {"offsetof.ciuki_dosvm_private_entry.padding", __builtin_offsetof(struct ciuki_dosvm_private_entry, padding), 53u},
    {"offsetof.ciuki_dosvm_private_entry.path", __builtin_offsetof(struct ciuki_dosvm_private_entry, path), 56u},
    {"constant.CIUKI_DOSVM_PRIVATE_FILE_MAX", CIUKI_DOSVM_PRIVATE_FILE_MAX, 8192u},
    {"constant.CIUKI_DOSVM_PRIVATE_PATH_MAX", CIUKI_DOSVM_PRIVATE_PATH_MAX, 128u},
    {"offsetof.ciuki_dosvm_clip.code_page", __builtin_offsetof(struct ciuki_dosvm_clip, code_page), 28u},
    {"offsetof.ciuki_dosvm_text.code_page", __builtin_offsetof(struct ciuki_dosvm_text, code_page), 20u},
    {"sizeof.ciuki_spawn_cwd_args", sizeof(struct ciuki_spawn_cwd_args), 36u},
    {"alignof.ciuki_spawn_cwd_args", _Alignof(struct ciuki_spawn_cwd_args), 4u},
    {"offsetof.ciuki_spawn_cwd_args.spawn", __builtin_offsetof(struct ciuki_spawn_cwd_args, spawn), 0u},
    {"offsetof.ciuki_spawn_cwd_args.cwd", __builtin_offsetof(struct ciuki_spawn_cwd_args, cwd), 32u},
    {"sizeof.ciuki_spawn_args", (uint32_t)(sizeof(struct ciuki_spawn_args)), 32u},
    {"alignof.ciuki_spawn_args", (uint32_t)(_Alignof(struct ciuki_spawn_args)), 4u},
    {"offsetof.ciuki_spawn_args.size", (uint32_t)(__builtin_offsetof(struct ciuki_spawn_args, size)), 0u},
    {"offsetof.ciuki_spawn_args.path", (uint32_t)(__builtin_offsetof(struct ciuki_spawn_args, path)), 4u},
    {"offsetof.ciuki_spawn_args.argv", (uint32_t)(__builtin_offsetof(struct ciuki_spawn_args, argv)), 8u},
    {"offsetof.ciuki_spawn_args.envp", (uint32_t)(__builtin_offsetof(struct ciuki_spawn_args, envp)), 12u},
    {"offsetof.ciuki_spawn_args.fd_list", (uint32_t)(__builtin_offsetof(struct ciuki_spawn_args, fd_list)), 16u},
    {"offsetof.ciuki_spawn_args.fd_count", (uint32_t)(__builtin_offsetof(struct ciuki_spawn_args, fd_count)), 20u},
    {"offsetof.ciuki_spawn_args.flags", (uint32_t)(__builtin_offsetof(struct ciuki_spawn_args, flags)), 24u},
    {"offsetof.ciuki_spawn_args.reserved", (uint32_t)(__builtin_offsetof(struct ciuki_spawn_args, reserved)), 28u},
    {"sizeof.ciuki_thread_args", (uint32_t)(sizeof(struct ciuki_thread_args)), 32u},
    {"alignof.ciuki_thread_args", (uint32_t)(_Alignof(struct ciuki_thread_args)), 4u},
    {"offsetof.ciuki_thread_args.size", (uint32_t)(__builtin_offsetof(struct ciuki_thread_args, size)), 0u},
    {"offsetof.ciuki_thread_args.entry", (uint32_t)(__builtin_offsetof(struct ciuki_thread_args, entry)), 4u},
    {"offsetof.ciuki_thread_args.argument", (uint32_t)(__builtin_offsetof(struct ciuki_thread_args, argument)), 8u},
    {"offsetof.ciuki_thread_args.return_trampoline", (uint32_t)(__builtin_offsetof(struct ciuki_thread_args, return_trampoline)), 12u},
    {"offsetof.ciuki_thread_args.stack_bytes", (uint32_t)(__builtin_offsetof(struct ciuki_thread_args, stack_bytes)), 16u},
    {"offsetof.ciuki_thread_args.flags", (uint32_t)(__builtin_offsetof(struct ciuki_thread_args, flags)), 20u},
    {"offsetof.ciuki_thread_args.reserved", (uint32_t)(__builtin_offsetof(struct ciuki_thread_args, reserved)), 24u},
    {"sizeof.ciuki_mmap_args", (uint32_t)(sizeof(struct ciuki_mmap_args)), 32u},
    {"alignof.ciuki_mmap_args", (uint32_t)(_Alignof(struct ciuki_mmap_args)), 4u},
    {"offsetof.ciuki_mmap_args.size", (uint32_t)(__builtin_offsetof(struct ciuki_mmap_args, size)), 0u},
    {"offsetof.ciuki_mmap_args.hint", (uint32_t)(__builtin_offsetof(struct ciuki_mmap_args, hint)), 4u},
    {"offsetof.ciuki_mmap_args.length", (uint32_t)(__builtin_offsetof(struct ciuki_mmap_args, length)), 8u},
    {"offsetof.ciuki_mmap_args.prot", (uint32_t)(__builtin_offsetof(struct ciuki_mmap_args, prot)), 12u},
    {"offsetof.ciuki_mmap_args.flags", (uint32_t)(__builtin_offsetof(struct ciuki_mmap_args, flags)), 16u},
    {"offsetof.ciuki_mmap_args.fd", (uint32_t)(__builtin_offsetof(struct ciuki_mmap_args, fd)), 20u},
    {"offsetof.ciuki_mmap_args.offset", (uint32_t)(__builtin_offsetof(struct ciuki_mmap_args, offset)), 24u},
    {"sizeof.ciuki_sigaction", (uint32_t)(sizeof(struct ciuki_sigaction)), 24u},
    {"alignof.ciuki_sigaction", (uint32_t)(_Alignof(struct ciuki_sigaction)), 4u},
    {"offsetof.ciuki_sigaction.handler", (uint32_t)(__builtin_offsetof(struct ciuki_sigaction, handler)), 0u},
    {"offsetof.ciuki_sigaction.flags", (uint32_t)(__builtin_offsetof(struct ciuki_sigaction, flags)), 4u},
    {"offsetof.ciuki_sigaction.mask", (uint32_t)(__builtin_offsetof(struct ciuki_sigaction, mask)), 8u},
    {"offsetof.ciuki_sigaction.restorer", (uint32_t)(__builtin_offsetof(struct ciuki_sigaction, restorer)), 16u},
    {"offsetof.ciuki_sigaction.reserved", (uint32_t)(__builtin_offsetof(struct ciuki_sigaction, reserved)), 20u},
    {"sizeof.ciuki_siginfo", (uint32_t)(sizeof(struct ciuki_siginfo)), 32u},
    {"alignof.ciuki_siginfo", (uint32_t)(_Alignof(struct ciuki_siginfo)), 4u},
    {"offsetof.ciuki_siginfo.signo", (uint32_t)(__builtin_offsetof(struct ciuki_siginfo, signo)), 0u},
    {"offsetof.ciuki_siginfo.code", (uint32_t)(__builtin_offsetof(struct ciuki_siginfo, code)), 4u},
    {"offsetof.ciuki_siginfo.error", (uint32_t)(__builtin_offsetof(struct ciuki_siginfo, error)), 8u},
    {"offsetof.ciuki_siginfo.sender_pid", (uint32_t)(__builtin_offsetof(struct ciuki_siginfo, sender_pid)), 12u},
    {"offsetof.ciuki_siginfo.fault_addr", (uint32_t)(__builtin_offsetof(struct ciuki_siginfo, fault_addr)), 16u},
    {"offsetof.ciuki_siginfo.vector", (uint32_t)(__builtin_offsetof(struct ciuki_siginfo, vector)), 20u},
    {"offsetof.ciuki_siginfo.trap_error", (uint32_t)(__builtin_offsetof(struct ciuki_siginfo, trap_error)), 24u},
    {"offsetof.ciuki_siginfo.reserved", (uint32_t)(__builtin_offsetof(struct ciuki_siginfo, reserved)), 28u},
    {"sizeof.ciuki_utsname", (uint32_t)(sizeof(struct ciuki_utsname)), 336u},
    {"alignof.ciuki_utsname", (uint32_t)(_Alignof(struct ciuki_utsname)), 4u},
    {"offsetof.ciuki_utsname.sysname", (uint32_t)(__builtin_offsetof(struct ciuki_utsname, sysname)), 0u},
    {"offsetof.ciuki_utsname.nodename", (uint32_t)(__builtin_offsetof(struct ciuki_utsname, nodename)), 65u},
    {"offsetof.ciuki_utsname.release", (uint32_t)(__builtin_offsetof(struct ciuki_utsname, release)), 130u},
    {"offsetof.ciuki_utsname.version", (uint32_t)(__builtin_offsetof(struct ciuki_utsname, version)), 195u},
    {"offsetof.ciuki_utsname.machine", (uint32_t)(__builtin_offsetof(struct ciuki_utsname, machine)), 260u},
    {"offsetof.ciuki_utsname.reserved", (uint32_t)(__builtin_offsetof(struct ciuki_utsname, reserved)), 325u},
    {"offsetof.ciuki_utsname.abi_version", (uint32_t)(__builtin_offsetof(struct ciuki_utsname, abi_version)), 328u},
    {"offsetof.ciuki_utsname.realtime_source", (uint32_t)(__builtin_offsetof(struct ciuki_utsname, realtime_source)), 332u},
    {"sizeof.ciuki_ucontext", (uint32_t)(sizeof(struct ciuki_ucontext)), 256u},
    {"alignof.ciuki_ucontext", (uint32_t)(_Alignof(struct ciuki_ucontext)), 4u},
    {"offsetof.ciuki_ucontext.size", (uint32_t)(__builtin_offsetof(struct ciuki_ucontext, size)), 0u},
    {"offsetof.ciuki_ucontext.flags", (uint32_t)(__builtin_offsetof(struct ciuki_ucontext, flags)), 4u},
    {"offsetof.ciuki_ucontext.link", (uint32_t)(__builtin_offsetof(struct ciuki_ucontext, link)), 8u},
    {"offsetof.ciuki_ucontext.stack_base", (uint32_t)(__builtin_offsetof(struct ciuki_ucontext, stack_base)), 12u},
    {"offsetof.ciuki_ucontext.stack_bytes", (uint32_t)(__builtin_offsetof(struct ciuki_ucontext, stack_bytes)), 16u},
    {"offsetof.ciuki_ucontext.stack_flags", (uint32_t)(__builtin_offsetof(struct ciuki_ucontext, stack_flags)), 20u},
    {"offsetof.ciuki_ucontext.mask", (uint32_t)(__builtin_offsetof(struct ciuki_ucontext, mask)), 24u},
    {"offsetof.ciuki_ucontext.gregs", (uint32_t)(__builtin_offsetof(struct ciuki_ucontext, gregs)), 32u},
    {"offsetof.ciuki_ucontext.cr2", (uint32_t)(__builtin_offsetof(struct ciuki_ucontext, cr2)), 108u},
    {"offsetof.ciuki_ucontext.fp_format", (uint32_t)(__builtin_offsetof(struct ciuki_ucontext, fp_format)), 112u},
    {"offsetof.ciuki_ucontext.fp_state", (uint32_t)(__builtin_offsetof(struct ciuki_ucontext, fp_state)), 116u},
    {"offsetof.ciuki_ucontext.reserved", (uint32_t)(__builtin_offsetof(struct ciuki_ucontext, reserved)), 224u},
    {"offsetof.ciuki_ucontext.gregs[0]", (uint32_t)(__builtin_offsetof(struct ciuki_ucontext, gregs[0])), 32u},
    {"offsetof.ciuki_ucontext.gregs[1]", (uint32_t)(__builtin_offsetof(struct ciuki_ucontext, gregs[1])), 36u},
    {"offsetof.ciuki_ucontext.gregs[2]", (uint32_t)(__builtin_offsetof(struct ciuki_ucontext, gregs[2])), 40u},
    {"offsetof.ciuki_ucontext.gregs[3]", (uint32_t)(__builtin_offsetof(struct ciuki_ucontext, gregs[3])), 44u},
    {"offsetof.ciuki_ucontext.gregs[4]", (uint32_t)(__builtin_offsetof(struct ciuki_ucontext, gregs[4])), 48u},
    {"offsetof.ciuki_ucontext.gregs[5]", (uint32_t)(__builtin_offsetof(struct ciuki_ucontext, gregs[5])), 52u},
    {"offsetof.ciuki_ucontext.gregs[6]", (uint32_t)(__builtin_offsetof(struct ciuki_ucontext, gregs[6])), 56u},
    {"offsetof.ciuki_ucontext.gregs[7]", (uint32_t)(__builtin_offsetof(struct ciuki_ucontext, gregs[7])), 60u},
    {"offsetof.ciuki_ucontext.gregs[8]", (uint32_t)(__builtin_offsetof(struct ciuki_ucontext, gregs[8])), 64u},
    {"offsetof.ciuki_ucontext.gregs[9]", (uint32_t)(__builtin_offsetof(struct ciuki_ucontext, gregs[9])), 68u},
    {"offsetof.ciuki_ucontext.gregs[10]", (uint32_t)(__builtin_offsetof(struct ciuki_ucontext, gregs[10])), 72u},
    {"offsetof.ciuki_ucontext.gregs[11]", (uint32_t)(__builtin_offsetof(struct ciuki_ucontext, gregs[11])), 76u},
    {"offsetof.ciuki_ucontext.gregs[12]", (uint32_t)(__builtin_offsetof(struct ciuki_ucontext, gregs[12])), 80u},
    {"offsetof.ciuki_ucontext.gregs[13]", (uint32_t)(__builtin_offsetof(struct ciuki_ucontext, gregs[13])), 84u},
    {"offsetof.ciuki_ucontext.gregs[14]", (uint32_t)(__builtin_offsetof(struct ciuki_ucontext, gregs[14])), 88u},
    {"offsetof.ciuki_ucontext.gregs[15]", (uint32_t)(__builtin_offsetof(struct ciuki_ucontext, gregs[15])), 92u},
    {"offsetof.ciuki_ucontext.gregs[16]", (uint32_t)(__builtin_offsetof(struct ciuki_ucontext, gregs[16])), 96u},
    {"offsetof.ciuki_ucontext.gregs[17]", (uint32_t)(__builtin_offsetof(struct ciuki_ucontext, gregs[17])), 100u},
    {"offsetof.ciuki_ucontext.gregs[18]", (uint32_t)(__builtin_offsetof(struct ciuki_ucontext, gregs[18])), 104u},
    {"sizeof.ciuki_signal_frame", (uint32_t)(sizeof(struct ciuki_signal_frame)), 320u},
    {"alignof.ciuki_signal_frame", (uint32_t)(_Alignof(struct ciuki_signal_frame)), 4u},
    {"offsetof.ciuki_signal_frame.restorer", (uint32_t)(__builtin_offsetof(struct ciuki_signal_frame, restorer)), 0u},
    {"offsetof.ciuki_signal_frame.signo", (uint32_t)(__builtin_offsetof(struct ciuki_signal_frame, signo)), 4u},
    {"offsetof.ciuki_signal_frame.siginfo_ptr", (uint32_t)(__builtin_offsetof(struct ciuki_signal_frame, siginfo_ptr)), 8u},
    {"offsetof.ciuki_signal_frame.context_ptr", (uint32_t)(__builtin_offsetof(struct ciuki_signal_frame, context_ptr)), 12u},
    {"offsetof.ciuki_signal_frame.size", (uint32_t)(__builtin_offsetof(struct ciuki_signal_frame, size)), 16u},
    {"offsetof.ciuki_signal_frame.version", (uint32_t)(__builtin_offsetof(struct ciuki_signal_frame, version)), 20u},
    {"offsetof.ciuki_signal_frame.token", (uint32_t)(__builtin_offsetof(struct ciuki_signal_frame, token)), 24u},
    {"offsetof.ciuki_signal_frame.info", (uint32_t)(__builtin_offsetof(struct ciuki_signal_frame, info)), 32u},
    {"offsetof.ciuki_signal_frame.context", (uint32_t)(__builtin_offsetof(struct ciuki_signal_frame, context)), 64u},
    {"sizeof.ciuki_tcb", (uint32_t)(sizeof(struct ciuki_tcb)), 64u},
    {"alignof.ciuki_tcb", (uint32_t)(_Alignof(struct ciuki_tcb)), 4u},
    {"offsetof.ciuki_tcb.self", (uint32_t)(__builtin_offsetof(struct ciuki_tcb, self)), 0u},
    {"offsetof.ciuki_tcb.tid", (uint32_t)(__builtin_offsetof(struct ciuki_tcb, tid)), 4u},
    {"offsetof.ciuki_tcb.reent", (uint32_t)(__builtin_offsetof(struct ciuki_tcb, reent)), 8u},
    {"offsetof.ciuki_tcb.pthread_private", (uint32_t)(__builtin_offsetof(struct ciuki_tcb, pthread_private)), 12u},
    {"offsetof.ciuki_tcb.stack_base", (uint32_t)(__builtin_offsetof(struct ciuki_tcb, stack_base)), 16u},
    {"offsetof.ciuki_tcb.stack_bytes", (uint32_t)(__builtin_offsetof(struct ciuki_tcb, stack_bytes)), 20u},
    {"offsetof.ciuki_tcb.flags", (uint32_t)(__builtin_offsetof(struct ciuki_tcb, flags)), 24u},
    {"offsetof.ciuki_tcb.reserved", (uint32_t)(__builtin_offsetof(struct ciuki_tcb, reserved)), 28u},
    {"sizeof.ciuki_surface_info", (uint32_t)(sizeof(struct ciuki_surface_info)), 24u},
    {"alignof.ciuki_surface_info", (uint32_t)(_Alignof(struct ciuki_surface_info)), 4u},
    {"offsetof.ciuki_surface_info.size", (uint32_t)(__builtin_offsetof(struct ciuki_surface_info, size)), 0u},
    {"offsetof.ciuki_surface_info.width", (uint32_t)(__builtin_offsetof(struct ciuki_surface_info, width)), 4u},
    {"offsetof.ciuki_surface_info.height", (uint32_t)(__builtin_offsetof(struct ciuki_surface_info, height)), 8u},
    {"offsetof.ciuki_surface_info.stride", (uint32_t)(__builtin_offsetof(struct ciuki_surface_info, stride)), 12u},
    {"offsetof.ciuki_surface_info.format", (uint32_t)(__builtin_offsetof(struct ciuki_surface_info, format)), 16u},
    {"offsetof.ciuki_surface_info.allocation_bytes", (uint32_t)(__builtin_offsetof(struct ciuki_surface_info, allocation_bytes)), 20u},
    {"sizeof.ciuki_display_mode", (uint32_t)sizeof(struct ciuki_display_mode), 12u},
    {"alignof.ciuki_display_mode", (uint32_t)_Alignof(struct ciuki_display_mode), 2u},
    {"offsetof.ciuki_display_mode.id", (uint32_t)__builtin_offsetof(struct ciuki_display_mode, id), 0u},
    {"offsetof.ciuki_display_mode.width", (uint32_t)__builtin_offsetof(struct ciuki_display_mode, width), 2u},
    {"offsetof.ciuki_display_mode.height", (uint32_t)__builtin_offsetof(struct ciuki_display_mode, height), 4u},
    {"offsetof.ciuki_display_mode.bpp", (uint32_t)__builtin_offsetof(struct ciuki_display_mode, bpp), 6u},
    {"offsetof.ciuki_display_mode.pitch", (uint32_t)__builtin_offsetof(struct ciuki_display_mode, pitch), 8u},
    {"offsetof.ciuki_display_mode.linear", (uint32_t)__builtin_offsetof(struct ciuki_display_mode, linear), 10u},
    {"offsetof.ciuki_display_mode.current", (uint32_t)__builtin_offsetof(struct ciuki_display_mode, current), 11u},
    {"sizeof.ciuki_display_info", (uint32_t)sizeof(struct ciuki_display_info), 1764u},
    {"alignof.ciuki_display_info", (uint32_t)_Alignof(struct ciuki_display_info), 4u},
    {"offsetof.ciuki_display_info.version", (uint32_t)__builtin_offsetof(struct ciuki_display_info, version), 0u},
    {"offsetof.ciuki_display_info.size", (uint32_t)__builtin_offsetof(struct ciuki_display_info, size), 4u},
    {"offsetof.ciuki_display_info.width", (uint32_t)__builtin_offsetof(struct ciuki_display_info, width), 8u},
    {"offsetof.ciuki_display_info.height", (uint32_t)__builtin_offsetof(struct ciuki_display_info, height), 10u},
    {"offsetof.ciuki_display_info.bpp", (uint32_t)__builtin_offsetof(struct ciuki_display_info, bpp), 12u},
    {"offsetof.ciuki_display_info.pitch", (uint32_t)__builtin_offsetof(struct ciuki_display_info, pitch), 14u},
    {"offsetof.ciuki_display_info.vram_bytes", (uint32_t)__builtin_offsetof(struct ciuki_display_info, vram_bytes), 16u},
    {"offsetof.ciuki_display_info.vbe_version", (uint32_t)__builtin_offsetof(struct ciuki_display_info, vbe_version), 20u},
    {"offsetof.ciuki_display_info.oem", (uint32_t)__builtin_offsetof(struct ciuki_display_info, oem), 24u},
    {"offsetof.ciuki_display_info.vendor", (uint32_t)__builtin_offsetof(struct ciuki_display_info, vendor), 88u},
    {"offsetof.ciuki_display_info.product", (uint32_t)__builtin_offsetof(struct ciuki_display_info, product), 152u},
    {"offsetof.ciuki_display_info.pci_vendor", (uint32_t)__builtin_offsetof(struct ciuki_display_info, pci_vendor), 216u},
    {"offsetof.ciuki_display_info.pci_device", (uint32_t)__builtin_offsetof(struct ciuki_display_info, pci_device), 218u},
    {"offsetof.ciuki_display_info.pci_class", (uint32_t)__builtin_offsetof(struct ciuki_display_info, pci_class), 220u},
    {"offsetof.ciuki_display_info.pci_subclass", (uint32_t)__builtin_offsetof(struct ciuki_display_info, pci_subclass), 222u},
    {"offsetof.ciuki_display_info.mode_count", (uint32_t)__builtin_offsetof(struct ciuki_display_info, mode_count), 224u},
    {"offsetof.ciuki_display_info.modes", (uint32_t)__builtin_offsetof(struct ciuki_display_info, modes), 228u},
    {"constant.CIUKI_DISPLAY_VERSION", (uint32_t)CIUKI_DISPLAY_VERSION, 2u},
    {"constant.CIUKI_DISPLAY_QUERY", (uint32_t)CIUKI_DISPLAY_QUERY, 0u},
    {"constant.CIUKI_DISPLAY_SET", (uint32_t)CIUKI_DISPLAY_SET, 1u},
    {"constant.CIUKI_SYS_DISPLAY", (uint32_t)CIUKI_SYS_DISPLAY, 74u},
    {"sizeof.ciuki_framebuffer_info", (uint32_t)(sizeof(struct ciuki_framebuffer_info)), 48u},
    {"alignof.ciuki_framebuffer_info", (uint32_t)(_Alignof(struct ciuki_framebuffer_info)), 4u},
    {"offsetof.ciuki_framebuffer_info.size", (uint32_t)(__builtin_offsetof(struct ciuki_framebuffer_info, size)), 0u},
    {"offsetof.ciuki_framebuffer_info.width", (uint32_t)(__builtin_offsetof(struct ciuki_framebuffer_info, width)), 4u},
    {"offsetof.ciuki_framebuffer_info.height", (uint32_t)(__builtin_offsetof(struct ciuki_framebuffer_info, height)), 8u},
    {"offsetof.ciuki_framebuffer_info.pitch", (uint32_t)(__builtin_offsetof(struct ciuki_framebuffer_info, pitch)), 12u},
    {"offsetof.ciuki_framebuffer_info.bpp", (uint32_t)(__builtin_offsetof(struct ciuki_framebuffer_info, bpp)), 16u},
    {"offsetof.ciuki_framebuffer_info.red_size", (uint32_t)(__builtin_offsetof(struct ciuki_framebuffer_info, red_size)), 20u},
    {"offsetof.ciuki_framebuffer_info.red_pos", (uint32_t)(__builtin_offsetof(struct ciuki_framebuffer_info, red_pos)), 24u},
    {"offsetof.ciuki_framebuffer_info.green_size", (uint32_t)(__builtin_offsetof(struct ciuki_framebuffer_info, green_size)), 28u},
    {"offsetof.ciuki_framebuffer_info.green_pos", (uint32_t)(__builtin_offsetof(struct ciuki_framebuffer_info, green_pos)), 32u},
    {"offsetof.ciuki_framebuffer_info.blue_size", (uint32_t)(__builtin_offsetof(struct ciuki_framebuffer_info, blue_size)), 36u},
    {"offsetof.ciuki_framebuffer_info.blue_pos", (uint32_t)(__builtin_offsetof(struct ciuki_framebuffer_info, blue_pos)), 40u},
    {"offsetof.ciuki_framebuffer_info.generation", (uint32_t)(__builtin_offsetof(struct ciuki_framebuffer_info, generation)), 44u},
    {"sizeof.ciuki_rect", (uint32_t)(sizeof(struct ciuki_rect)), 24u},
    {"alignof.ciuki_rect", (uint32_t)(_Alignof(struct ciuki_rect)), 4u},
    {"offsetof.ciuki_rect.src_x", (uint32_t)(__builtin_offsetof(struct ciuki_rect, src_x)), 0u},
    {"offsetof.ciuki_rect.src_y", (uint32_t)(__builtin_offsetof(struct ciuki_rect, src_y)), 4u},
    {"offsetof.ciuki_rect.dst_x", (uint32_t)(__builtin_offsetof(struct ciuki_rect, dst_x)), 8u},
    {"offsetof.ciuki_rect.dst_y", (uint32_t)(__builtin_offsetof(struct ciuki_rect, dst_y)), 12u},
    {"offsetof.ciuki_rect.width", (uint32_t)(__builtin_offsetof(struct ciuki_rect, width)), 16u},
    {"offsetof.ciuki_rect.height", (uint32_t)(__builtin_offsetof(struct ciuki_rect, height)), 20u},
    {"sizeof.ciuki_input_event", (uint32_t)(sizeof(struct ciuki_input_event)), 40u},
    {"alignof.ciuki_input_event", (uint32_t)(_Alignof(struct ciuki_input_event)), 4u},
    {"offsetof.ciuki_input_event.sequence", (uint32_t)(__builtin_offsetof(struct ciuki_input_event, sequence)), 0u},
    {"offsetof.ciuki_input_event.source", (uint32_t)(__builtin_offsetof(struct ciuki_input_event, source)), 4u},
    {"offsetof.ciuki_input_event.generation", (uint32_t)(__builtin_offsetof(struct ciuki_input_event, generation)), 8u},
    {"offsetof.ciuki_input_event.type", (uint32_t)(__builtin_offsetof(struct ciuki_input_event, type)), 12u},
    {"offsetof.ciuki_input_event.monotonic_ns", (uint32_t)(__builtin_offsetof(struct ciuki_input_event, monotonic_ns)), 16u},
    {"offsetof.ciuki_input_event.code", (uint32_t)(__builtin_offsetof(struct ciuki_input_event, code)), 24u},
    {"offsetof.ciuki_input_event.value", (uint32_t)(__builtin_offsetof(struct ciuki_input_event, value)), 28u},
    {"offsetof.ciuki_input_event.value2", (uint32_t)(__builtin_offsetof(struct ciuki_input_event, value2)), 32u},
    {"offsetof.ciuki_input_event.lost_count", (uint32_t)(__builtin_offsetof(struct ciuki_input_event, lost_count)), 36u},
    {"sizeof.ciuki_message", (uint32_t)(sizeof(struct ciuki_message)), 288u},
    {"alignof.ciuki_message", (uint32_t)(_Alignof(struct ciuki_message)), 4u},
    {"offsetof.ciuki_message.length", (uint32_t)(__builtin_offsetof(struct ciuki_message, length)), 0u},
    {"offsetof.ciuki_message.fd_count", (uint32_t)(__builtin_offsetof(struct ciuki_message, fd_count)), 4u},
    {"offsetof.ciuki_message.fds", (uint32_t)(__builtin_offsetof(struct ciuki_message, fds)), 8u},
    {"offsetof.ciuki_message.sender_pid", (uint32_t)(__builtin_offsetof(struct ciuki_message, sender_pid)), 24u},
    {"offsetof.ciuki_message.sender_tid", (uint32_t)(__builtin_offsetof(struct ciuki_message, sender_tid)), 28u},
    {"offsetof.ciuki_message.data", (uint32_t)(__builtin_offsetof(struct ciuki_message, data)), 32u},
    {"sizeof.ciuki_pthread_mutex", (uint32_t)(sizeof(struct ciuki_pthread_mutex)), 32u},
    {"alignof.ciuki_pthread_mutex", (uint32_t)(_Alignof(struct ciuki_pthread_mutex)), 4u},
    {"offsetof.ciuki_pthread_mutex.words", (uint32_t)(__builtin_offsetof(struct ciuki_pthread_mutex, words)), 0u},
    {"sizeof.ciuki_pthread_cond", (uint32_t)(sizeof(struct ciuki_pthread_cond)), 16u},
    {"alignof.ciuki_pthread_cond", (uint32_t)(_Alignof(struct ciuki_pthread_cond)), 4u},
    {"offsetof.ciuki_pthread_cond.words", (uint32_t)(__builtin_offsetof(struct ciuki_pthread_cond, words)), 0u},
    {"sizeof.ciuki_pthread_attr", (uint32_t)(sizeof(struct ciuki_pthread_attr)), 16u},
    {"alignof.ciuki_pthread_attr", (uint32_t)(_Alignof(struct ciuki_pthread_attr)), 4u},
    {"offsetof.ciuki_pthread_attr.stack_bytes", (uint32_t)(__builtin_offsetof(struct ciuki_pthread_attr, stack_bytes)), 0u},
    {"offsetof.ciuki_pthread_attr.detached", (uint32_t)(__builtin_offsetof(struct ciuki_pthread_attr, detached)), 4u},
    {"offsetof.ciuki_pthread_attr.reserved", (uint32_t)(__builtin_offsetof(struct ciuki_pthread_attr, reserved)), 8u},
    {"sizeof.ciuki_pthread_mutexattr", (uint32_t)(sizeof(struct ciuki_pthread_mutexattr)), 8u},
    {"alignof.ciuki_pthread_mutexattr", (uint32_t)(_Alignof(struct ciuki_pthread_mutexattr)), 4u},
    {"offsetof.ciuki_pthread_mutexattr.type", (uint32_t)(__builtin_offsetof(struct ciuki_pthread_mutexattr, type)), 0u},
    {"offsetof.ciuki_pthread_mutexattr.reserved", (uint32_t)(__builtin_offsetof(struct ciuki_pthread_mutexattr, reserved)), 4u},
    {"sizeof.ciuki_pthread_condattr", (uint32_t)(sizeof(struct ciuki_pthread_condattr)), 8u},
    {"alignof.ciuki_pthread_condattr", (uint32_t)(_Alignof(struct ciuki_pthread_condattr)), 4u},
    {"offsetof.ciuki_pthread_condattr.clock_id", (uint32_t)(__builtin_offsetof(struct ciuki_pthread_condattr, clock_id)), 0u},
    {"offsetof.ciuki_pthread_condattr.reserved", (uint32_t)(__builtin_offsetof(struct ciuki_pthread_condattr, reserved)), 4u},
};

static int fail(const char *key, const char *reason)
{
    fprintf(stderr, "abi layout: FAIL: %s: %s\n", key, reason);
    return 1;
}

int main(int argc, char **argv)
{
    /* fx-xprocwin round 7: the window directory's reply bounds (server.h). */
    if(w32r_directory_reply_max(W32R_WINDOW_GET)!=1101u || w32r_directory_reply_max(W32R_WINDOW_ENUM)!=1101u ||
       w32r_directory_reply_max(W32R_WINDOW_CLASS)!=W32R_NAME || w32r_directory_reply_max(W32R_WINDOW_ALLOC) ||
       w32r_directory_reply_max(W32R_WINDOW_SET) || w32r_directory_reply_max(W32R_WINDOW_FREE) ||
       w32r_directory_reply_max(W32R_WINDOW_CHILDREN)!=W32R_DATA+W32R_NAME)
        return fail("w32r_directory_reply_max","window directory reply bound differs");
    /* Literal GUID oracle, independent of the producer's format tables.
     * Wine 10.0 include/dinput.h, predefined object types. */
    const GUID *force_guids[]={&GUID_ConstantForce,&GUID_RampForce,&GUID_Square,&GUID_Sine,&GUID_Triangle,&GUID_SawtoothUp,&GUID_SawtoothDown,&GUID_Spring,&GUID_Damper,&GUID_Inertia,&GUID_Friction};
    const uint8_t force_tail[]={0x9a,0xd0,0,0xa0,0xc9,0xa0,0x6e,0x35};
    for(unsigned i=0;i<11;i++)
        if(force_guids[i]->Data1!=0x13541c20u+i || force_guids[i]->Data2!=0x8e33 || force_guids[i]->Data3!=0x11d0 || memcmp(force_guids[i]->Data4,force_tail,sizeof(force_tail)))
            return fail("DirectInput force GUID","SDK value differs");
    if(IID_IDirectInputEffect.Data1!=0xe7e1f7c0u || IID_IDirectInputEffect.Data2!=0x88d2 || IID_IDirectInputEffect.Data3!=0x11d0 || memcmp(IID_IDirectInputEffect.Data4,force_tail,sizeof(force_tail)))
        return fail("DirectInput effect IID","SDK value differs");
    const GUID *joystick_guids[] = {&GUID_RxAxis, &GUID_RyAxis, &GUID_RzAxis,
                                    &GUID_Slider, &GUID_POV};
    const uint32_t joystick_data1[] = {0xa36d02f4, 0xa36d02f5, 0xa36d02e3,
                                       0xa36d02e4, 0xa36d02f2};
    const uint8_t joystick_tail[] = {0xbf,0xc7,0x44,0x45,0x53,0x54,0,0};
    for (unsigned i=0;i<5;i++)
        if (joystick_guids[i]->Data1!=joystick_data1[i] ||
            joystick_guids[i]->Data2!=0xc9f3 || joystick_guids[i]->Data3!=0x11cf ||
            memcmp(joystick_guids[i]->Data4,joystick_tail,sizeof(joystick_tail)))
            return fail("DirectInput joystick GUID", "SDK value differs");
    if (c_dfDIJoystick.dwSize!=sizeof(DIDATAFORMAT) ||
        c_dfDIJoystick.dwObjSize!=sizeof(DIOBJECTDATAFORMAT) ||
        c_dfDIJoystick.dwFlags!=1 || c_dfDIJoystick.dwDataSize!=80 ||
        c_dfDIJoystick.dwNumObjs!=44 || !c_dfDIJoystick.rgodf ||
        c_dfDIJoystick2.dwSize!=sizeof(DIDATAFORMAT) ||
        c_dfDIJoystick2.dwObjSize!=sizeof(DIOBJECTDATAFORMAT) ||
        c_dfDIJoystick2.dwFlags!=1 || c_dfDIJoystick2.dwDataSize!=272 ||
        c_dfDIJoystick2.dwNumObjs!=164 || !c_dfDIJoystick2.rgodf)
        return fail("DirectInput joystick formats", "SDK descriptor differs");
    /* The dump is a flat JSON object of unsigned integers. Parse it strictly:
     * reject missing/duplicate/extra keys and trailing data, not just mismatches.
     */
    const size_t count = sizeof(expectations) / sizeof(expectations[0]);
    unsigned char seen[sizeof(expectations) / sizeof(expectations[0])] = {0};
    FILE *input;
    size_t found = 0;
    int c;
    if (argc != 2) return fail("usage", "abi_layout_test target.json");
    input = fopen(argv[1], "r");
    if (!input) return fail(argv[1], "cannot open target dump");
    do { c = fgetc(input); } while (c == ' ' || c == '\n' || c == '\t' || c == '\r');
    if (c != '{') { fclose(input); return fail("JSON", "expected object"); }
    for (;;) {
        char key[160];
        unsigned long long value = 0;
        size_t length = 0, index;
        do { c = fgetc(input); } while (c == ' ' || c == '\n' || c == '\t' || c == '\r');
        if (c != '"') { fclose(input); return fail("JSON", "expected key"); }
        while ((c = fgetc(input)) != '"') {
            if (c < 32 || c == '\\' || length + 1 >= sizeof(key)) {
                fclose(input); return fail("JSON", "invalid key");
            }
            key[length++] = (char)c;
        }
        key[length] = '\0';
        do { c = fgetc(input); } while (c == ' ' || c == '\n' || c == '\t' || c == '\r');
        if (c != ':') { fclose(input); return fail(key, "expected colon"); }
        do { c = fgetc(input); } while (c == ' ' || c == '\n' || c == '\t' || c == '\r');
        if (c < '0' || c > '9') { fclose(input); return fail(key, "expected unsigned value"); }
        do {
            value = value * 10 + (unsigned)(c - '0');
            if (value > UINT32_MAX) { fclose(input); return fail(key, "value overflow"); }
            c = fgetc(input);
        } while (c >= '0' && c <= '9');
        for (index = 0; index < count; ++index)
            if (strcmp(key, expectations[index].key) == 0) break;
        if (index == count) { fclose(input); return fail(key, "unexpected target entry"); }
        if (seen[index]) { fclose(input); return fail(key, "duplicate target entry"); }
        seen[index] = 1;
        ++found;
        int check_native = 1;
#if !defined(__i386__)
        /* Native LP64 objects are not the target C model. Wire-record values
         * are still checked natively; the i686 dump checks target-only keys.
         */
        if (strncmp(key, "target.", 7) == 0) check_native = 0;
#endif
        if (value != expectations[index].expected ||
            (check_native && expectations[index].native != expectations[index].expected)) {
            fprintf(stderr, "abi layout: %s: target=%llu native=%u contract=%u\n",
                    key, value, expectations[index].native, expectations[index].expected);
            fclose(input); return 1;
        }
        while (c == ' ' || c == '\n' || c == '\t' || c == '\r') c = fgetc(input);
        if (c == '}') break;
        if (c != ',') { fclose(input); return fail(key, "expected comma or end"); }
    }
    do { c = fgetc(input); } while (c == ' ' || c == '\n' || c == '\t' || c == '\r');
    if (c != EOF || ferror(input)) { fclose(input); return fail("JSON", "trailing data/read error"); }
    fclose(input);
    for (size_t i = 0; i < count; ++i)
        if (!seen[i]) return fail(expectations[i].key, "missing target entry");
    if (found != count) return fail("JSON", "wrong entry count");

    /* Function/aggregate macros cannot appear in the numeric object table. */
    const struct ciuki_pthread_mutex mutex = CIUKI_PTHREAD_MUTEX_INITIALIZER;
    const struct ciuki_pthread_cond cond = CIUKI_PTHREAD_COND_INITIALIZER;
    for (size_t i = 0; i < 8; ++i)
        if (mutex.words[i] != 0) return fail("mutex initializer", "nonzero word");
    for (size_t i = 0; i < 4; ++i)
        if (cond.words[i] != 0) return fail("condition initializer", "nonzero word");
    if (!WIFEXITED(9472) || WEXITSTATUS(9472) != 37 || WIFSIGNALED(9472) ||
        WIFEXITED(11) || !WIFSIGNALED(11) || WTERMSIG(11) != 11 ||
        CIUKI_SIGBIT(SIGINT) != UINT64_C(2) ||
        CIUKI_SIGBIT(SIGCHLD) != UINT64_C(65536))
        return fail("signal/wait macros", "contract result differs");
    printf("abi layout: PASS (%zu target/native contract checks; off_t=8 time_t=8)\n", count);
    fflush(stdout);
    return 0;
}

/* G31 public Win32 printing records and constants. */
#if !defined(__i386__) && !defined(W32_HOST_MODEL)
/* The native fallback checks fixed-width constants; i386 compilation below
 * remains the authority for the pointer-containing SDK record layouts. */
#define W32_HOST_MODEL
#endif
#include "../../sdk/win32/include/w32/printing.h"
/* fx-bc: opaque DEVMODE/DRIVER_INFO buffers do not create public records. */
_Static_assert(__builtin_types_compatible_p(__typeof__(&DocumentPropertiesA),
    LONG (W32API *)(void *,void *,char *,void *,void *,DWORD)),"DocumentPropertiesA signature");
_Static_assert(__builtin_types_compatible_p(__typeof__(&DocumentPropertiesW),
    LONG (W32API *)(void *,void *,WCHAR *,void *,void *,DWORD)),"DocumentPropertiesW signature");
_Static_assert(__builtin_types_compatible_p(__typeof__(&DeviceCapabilitiesA),
    int (W32API *)(const char *,const char *,uint16_t,char *,const void *)),"DeviceCapabilitiesA signature");
_Static_assert(__builtin_types_compatible_p(__typeof__(&DeviceCapabilitiesW),
    int (W32API *)(const WCHAR *,const WCHAR *,uint16_t,WCHAR *,const void *)),"DeviceCapabilitiesW signature");
_Static_assert(__builtin_types_compatible_p(__typeof__(&GetPrinterDriverA),
    BOOL (W32API *)(void *,char *,DWORD,void *,DWORD,DWORD *)),"GetPrinterDriverA signature");
_Static_assert(__builtin_types_compatible_p(__typeof__(&GetPrinterDriverW),
    BOOL (W32API *)(void *,WCHAR *,DWORD,void *,DWORD,DWORD *)),"GetPrinterDriverW signature");
_Static_assert(PRINTER_ENUM_DEFAULT==1u,"G31 PRINTER_ENUM_DEFAULT");
_Static_assert(PRINTER_ENUM_LOCAL==2u,"G31 PRINTER_ENUM_LOCAL");
_Static_assert(PRINTER_ENUM_CONNECTIONS==4u,"G31 PRINTER_ENUM_CONNECTIONS");
_Static_assert(PRINTER_ATTRIBUTE_DEFAULT==4u,"G31 PRINTER_ATTRIBUTE_DEFAULT");
_Static_assert(PRINTER_ATTRIBUTE_LOCAL==0x40u,"G31 PRINTER_ATTRIBUTE_LOCAL");
_Static_assert(PRINTER_ATTRIBUTE_WORK_OFFLINE==0x400u,"fx-bc-pr PRINTER_ATTRIBUTE_WORK_OFFLINE");
_Static_assert(PORT_TYPE_WRITE==1u,"fx-is5boot PORT_TYPE_WRITE");
_Static_assert(PORT_TYPE_READ==2u,"fx-is5boot PORT_TYPE_READ");
_Static_assert(PRINTER_CONTROL_PAUSE==1u,"G31 PRINTER_CONTROL_PAUSE");
_Static_assert(PRINTER_CONTROL_RESUME==2u,"G31 PRINTER_CONTROL_RESUME");
_Static_assert(PRINTER_CONTROL_PURGE==3u,"G31 PRINTER_CONTROL_PURGE");
_Static_assert(JOB_CONTROL_PAUSE==1u,"G31 JOB_CONTROL_PAUSE");
_Static_assert(JOB_CONTROL_RESUME==2u,"G31 JOB_CONTROL_RESUME");
_Static_assert(JOB_CONTROL_CANCEL==3u,"G31 JOB_CONTROL_CANCEL");
_Static_assert(JOB_CONTROL_DELETE==5u,"G31 JOB_CONTROL_DELETE");
_Static_assert(JOB_STATUS_PAUSED==1u,"G31 JOB_STATUS_PAUSED");
_Static_assert(JOB_STATUS_ERROR==2u,"G31 JOB_STATUS_ERROR");
_Static_assert(JOB_STATUS_PRINTING==0x10u,"G31 JOB_STATUS_PRINTING");
_Static_assert(JOB_STATUS_OFFLINE==0x20u,"G31 JOB_STATUS_OFFLINE");
/* fx-bc-pr native driver records, checked against the i386 SDK ABI. */
#if defined(__i386__)
_Static_assert(sizeof(DRIVER_INFO_1A)==4,"DRIVER_INFO_1A size");
_Static_assert(_Alignof(DRIVER_INFO_1A)==4,"DRIVER_INFO_1A alignment");
_Static_assert(__builtin_offsetof(DRIVER_INFO_1A,pName)==0,"DRIVER_INFO_1A.pName");
_Static_assert(sizeof(DRIVER_INFO_2A)==24,"DRIVER_INFO_2A size");
_Static_assert(_Alignof(DRIVER_INFO_2A)==4,"DRIVER_INFO_2A alignment");
_Static_assert(__builtin_offsetof(DRIVER_INFO_2A,cVersion)==0,"DRIVER_INFO_2A.cVersion");
_Static_assert(__builtin_offsetof(DRIVER_INFO_2A,pName)==4,"DRIVER_INFO_2A.pName");
_Static_assert(__builtin_offsetof(DRIVER_INFO_2A,pEnvironment)==8,"DRIVER_INFO_2A.pEnvironment");
_Static_assert(__builtin_offsetof(DRIVER_INFO_2A,pDriverPath)==12,"DRIVER_INFO_2A.pDriverPath");
_Static_assert(__builtin_offsetof(DRIVER_INFO_2A,pDataFile)==16,"DRIVER_INFO_2A.pDataFile");
_Static_assert(__builtin_offsetof(DRIVER_INFO_2A,pConfigFile)==20,"DRIVER_INFO_2A.pConfigFile");
_Static_assert(sizeof(DRIVER_INFO_1W)==4,"DRIVER_INFO_1W size");
_Static_assert(_Alignof(DRIVER_INFO_1W)==4,"DRIVER_INFO_1W alignment");
_Static_assert(__builtin_offsetof(DRIVER_INFO_1W,pName)==0,"DRIVER_INFO_1W.pName");
_Static_assert(sizeof(DRIVER_INFO_2W)==24,"DRIVER_INFO_2W size");
_Static_assert(_Alignof(DRIVER_INFO_2W)==4,"DRIVER_INFO_2W alignment");
_Static_assert(__builtin_offsetof(DRIVER_INFO_2W,cVersion)==0,"DRIVER_INFO_2W.cVersion");
_Static_assert(__builtin_offsetof(DRIVER_INFO_2W,pName)==4,"DRIVER_INFO_2W.pName");
_Static_assert(__builtin_offsetof(DRIVER_INFO_2W,pEnvironment)==8,"DRIVER_INFO_2W.pEnvironment");
_Static_assert(__builtin_offsetof(DRIVER_INFO_2W,pDriverPath)==12,"DRIVER_INFO_2W.pDriverPath");
_Static_assert(__builtin_offsetof(DRIVER_INFO_2W,pDataFile)==16,"DRIVER_INFO_2W.pDataFile");
_Static_assert(__builtin_offsetof(DRIVER_INFO_2W,pConfigFile)==20,"DRIVER_INFO_2W.pConfigFile");
#endif
#if defined(__i386__)
_Static_assert(sizeof(W32_PRINT_TIME)==16,"G31 W32_PRINT_TIME size");
_Static_assert(_Alignof(W32_PRINT_TIME)==2,"G31 W32_PRINT_TIME alignment");
_Static_assert(__builtin_offsetof(W32_PRINT_TIME,wYear)==0,"G31 W32_PRINT_TIME.wYear");
_Static_assert(__builtin_offsetof(W32_PRINT_TIME,wMonth)==2,"G31 W32_PRINT_TIME.wMonth");
_Static_assert(__builtin_offsetof(W32_PRINT_TIME,wDayOfWeek)==4,"G31 W32_PRINT_TIME.wDayOfWeek");
_Static_assert(__builtin_offsetof(W32_PRINT_TIME,wDay)==6,"G31 W32_PRINT_TIME.wDay");
_Static_assert(__builtin_offsetof(W32_PRINT_TIME,wHour)==8,"G31 W32_PRINT_TIME.wHour");
_Static_assert(__builtin_offsetof(W32_PRINT_TIME,wMinute)==10,"G31 W32_PRINT_TIME.wMinute");
_Static_assert(__builtin_offsetof(W32_PRINT_TIME,wSecond)==12,"G31 W32_PRINT_TIME.wSecond");
_Static_assert(__builtin_offsetof(W32_PRINT_TIME,wMilliseconds)==14,"G31 W32_PRINT_TIME.wMilliseconds");
_Static_assert(sizeof(DOCINFOA)==20,"G31 DOCINFOA size");
_Static_assert(_Alignof(DOCINFOA)==4,"G31 DOCINFOA alignment");
_Static_assert(__builtin_offsetof(DOCINFOA,cbSize)==0,"G31 DOCINFOA.cbSize");
_Static_assert(__builtin_offsetof(DOCINFOA,lpszDocName)==4,"G31 DOCINFOA.lpszDocName");
_Static_assert(__builtin_offsetof(DOCINFOA,lpszOutput)==8,"G31 DOCINFOA.lpszOutput");
_Static_assert(__builtin_offsetof(DOCINFOA,lpszDatatype)==12,"G31 DOCINFOA.lpszDatatype");
_Static_assert(__builtin_offsetof(DOCINFOA,fwType)==16,"G31 DOCINFOA.fwType");
_Static_assert(sizeof(DOCINFOW)==20,"G31 DOCINFOW size");
_Static_assert(_Alignof(DOCINFOW)==4,"G31 DOCINFOW alignment");
_Static_assert(__builtin_offsetof(DOCINFOW,cbSize)==0,"G31 DOCINFOW.cbSize");
_Static_assert(__builtin_offsetof(DOCINFOW,lpszDocName)==4,"G31 DOCINFOW.lpszDocName");
_Static_assert(__builtin_offsetof(DOCINFOW,lpszOutput)==8,"G31 DOCINFOW.lpszOutput");
_Static_assert(__builtin_offsetof(DOCINFOW,lpszDatatype)==12,"G31 DOCINFOW.lpszDatatype");
_Static_assert(__builtin_offsetof(DOCINFOW,fwType)==16,"G31 DOCINFOW.fwType");
_Static_assert(sizeof(DOC_INFO_1A)==12,"G31 DOC_INFO_1A size");
_Static_assert(_Alignof(DOC_INFO_1A)==4,"G31 DOC_INFO_1A alignment");
_Static_assert(__builtin_offsetof(DOC_INFO_1A,pDocName)==0,"G31 DOC_INFO_1A.pDocName");
_Static_assert(__builtin_offsetof(DOC_INFO_1A,pOutputFile)==4,"G31 DOC_INFO_1A.pOutputFile");
_Static_assert(__builtin_offsetof(DOC_INFO_1A,pDatatype)==8,"G31 DOC_INFO_1A.pDatatype");
_Static_assert(sizeof(DOC_INFO_1W)==12,"G31 DOC_INFO_1W size");
_Static_assert(_Alignof(DOC_INFO_1W)==4,"G31 DOC_INFO_1W alignment");
_Static_assert(__builtin_offsetof(DOC_INFO_1W,pDocName)==0,"G31 DOC_INFO_1W.pDocName");
_Static_assert(__builtin_offsetof(DOC_INFO_1W,pOutputFile)==4,"G31 DOC_INFO_1W.pOutputFile");
_Static_assert(__builtin_offsetof(DOC_INFO_1W,pDatatype)==8,"G31 DOC_INFO_1W.pDatatype");
_Static_assert(sizeof(PRINTER_INFO_1A)==16,"G31 PRINTER_INFO_1A size");
_Static_assert(_Alignof(PRINTER_INFO_1A)==4,"G31 PRINTER_INFO_1A alignment");
_Static_assert(__builtin_offsetof(PRINTER_INFO_1A,Flags)==0,"G31 PRINTER_INFO_1A.Flags");
_Static_assert(__builtin_offsetof(PRINTER_INFO_1A,pDescription)==4,"G31 PRINTER_INFO_1A.pDescription");
_Static_assert(__builtin_offsetof(PRINTER_INFO_1A,pName)==8,"G31 PRINTER_INFO_1A.pName");
_Static_assert(__builtin_offsetof(PRINTER_INFO_1A,pComment)==12,"G31 PRINTER_INFO_1A.pComment");
_Static_assert(sizeof(PRINTER_INFO_1W)==16,"G31 PRINTER_INFO_1W size");
_Static_assert(_Alignof(PRINTER_INFO_1W)==4,"G31 PRINTER_INFO_1W alignment");
_Static_assert(__builtin_offsetof(PRINTER_INFO_1W,Flags)==0,"G31 PRINTER_INFO_1W.Flags");
_Static_assert(__builtin_offsetof(PRINTER_INFO_1W,pDescription)==4,"G31 PRINTER_INFO_1W.pDescription");
_Static_assert(__builtin_offsetof(PRINTER_INFO_1W,pName)==8,"G31 PRINTER_INFO_1W.pName");
_Static_assert(__builtin_offsetof(PRINTER_INFO_1W,pComment)==12,"G31 PRINTER_INFO_1W.pComment");
_Static_assert(sizeof(PRINTER_INFO_4A)==12,"G31 PRINTER_INFO_4A size");
_Static_assert(_Alignof(PRINTER_INFO_4A)==4,"G31 PRINTER_INFO_4A alignment");
_Static_assert(__builtin_offsetof(PRINTER_INFO_4A,pPrinterName)==0,"G31 PRINTER_INFO_4A.pPrinterName");
_Static_assert(__builtin_offsetof(PRINTER_INFO_4A,pServerName)==4,"G31 PRINTER_INFO_4A.pServerName");
_Static_assert(__builtin_offsetof(PRINTER_INFO_4A,Attributes)==8,"G31 PRINTER_INFO_4A.Attributes");
_Static_assert(sizeof(PRINTER_INFO_4W)==12,"G31 PRINTER_INFO_4W size");
_Static_assert(_Alignof(PRINTER_INFO_4W)==4,"G31 PRINTER_INFO_4W alignment");
_Static_assert(__builtin_offsetof(PRINTER_INFO_4W,pPrinterName)==0,"G31 PRINTER_INFO_4W.pPrinterName");
_Static_assert(__builtin_offsetof(PRINTER_INFO_4W,pServerName)==4,"G31 PRINTER_INFO_4W.pServerName");
_Static_assert(__builtin_offsetof(PRINTER_INFO_4W,Attributes)==8,"G31 PRINTER_INFO_4W.Attributes");
_Static_assert(sizeof(PRINTER_INFO_5A)==20,"G31 PRINTER_INFO_5A size");
_Static_assert(_Alignof(PRINTER_INFO_5A)==4,"G31 PRINTER_INFO_5A alignment");
_Static_assert(__builtin_offsetof(PRINTER_INFO_5A,pPrinterName)==0,"G31 PRINTER_INFO_5A.pPrinterName");
_Static_assert(__builtin_offsetof(PRINTER_INFO_5A,pPortName)==4,"G31 PRINTER_INFO_5A.pPortName");
_Static_assert(__builtin_offsetof(PRINTER_INFO_5A,Attributes)==8,"G31 PRINTER_INFO_5A.Attributes");
_Static_assert(__builtin_offsetof(PRINTER_INFO_5A,DeviceNotSelectedTimeout)==12,"G31 PRINTER_INFO_5A.DeviceNotSelectedTimeout");
_Static_assert(__builtin_offsetof(PRINTER_INFO_5A,TransmissionRetryTimeout)==16,"G31 PRINTER_INFO_5A.TransmissionRetryTimeout");
_Static_assert(sizeof(PRINTER_INFO_5W)==20,"G31 PRINTER_INFO_5W size");
_Static_assert(_Alignof(PRINTER_INFO_5W)==4,"G31 PRINTER_INFO_5W alignment");
_Static_assert(__builtin_offsetof(PRINTER_INFO_5W,pPrinterName)==0,"G31 PRINTER_INFO_5W.pPrinterName");
_Static_assert(__builtin_offsetof(PRINTER_INFO_5W,pPortName)==4,"G31 PRINTER_INFO_5W.pPortName");
_Static_assert(__builtin_offsetof(PRINTER_INFO_5W,Attributes)==8,"G31 PRINTER_INFO_5W.Attributes");
_Static_assert(__builtin_offsetof(PRINTER_INFO_5W,DeviceNotSelectedTimeout)==12,"G31 PRINTER_INFO_5W.DeviceNotSelectedTimeout");
_Static_assert(__builtin_offsetof(PRINTER_INFO_5W,TransmissionRetryTimeout)==16,"G31 PRINTER_INFO_5W.TransmissionRetryTimeout");
_Static_assert(sizeof(PORT_INFO_1A)==4,"fx-is5boot PORT_INFO_1A size");
_Static_assert(_Alignof(PORT_INFO_1A)==4,"fx-is5boot PORT_INFO_1A alignment");
_Static_assert(__builtin_offsetof(PORT_INFO_1A,pName)==0,"fx-is5boot PORT_INFO_1A.pName");
_Static_assert(sizeof(PORT_INFO_1W)==4,"fx-is5boot PORT_INFO_1W size");
_Static_assert(_Alignof(PORT_INFO_1W)==4,"fx-is5boot PORT_INFO_1W alignment");
_Static_assert(__builtin_offsetof(PORT_INFO_1W,pName)==0,"fx-is5boot PORT_INFO_1W.pName");
_Static_assert(sizeof(PORT_INFO_2A)==20,"fx-is5boot PORT_INFO_2A size");
_Static_assert(_Alignof(PORT_INFO_2A)==4,"fx-is5boot PORT_INFO_2A alignment");
_Static_assert(__builtin_offsetof(PORT_INFO_2A,pPortName)==0,"fx-is5boot PORT_INFO_2A.pPortName");
_Static_assert(__builtin_offsetof(PORT_INFO_2A,pMonitorName)==4,"fx-is5boot PORT_INFO_2A.pMonitorName");
_Static_assert(__builtin_offsetof(PORT_INFO_2A,pDescription)==8,"fx-is5boot PORT_INFO_2A.pDescription");
_Static_assert(__builtin_offsetof(PORT_INFO_2A,fPortType)==12,"fx-is5boot PORT_INFO_2A.fPortType");
_Static_assert(__builtin_offsetof(PORT_INFO_2A,Reserved)==16,"fx-is5boot PORT_INFO_2A.Reserved");
_Static_assert(sizeof(PORT_INFO_2W)==20,"fx-is5boot PORT_INFO_2W size");
_Static_assert(_Alignof(PORT_INFO_2W)==4,"fx-is5boot PORT_INFO_2W alignment");
_Static_assert(__builtin_offsetof(PORT_INFO_2W,pPortName)==0,"fx-is5boot PORT_INFO_2W.pPortName");
_Static_assert(__builtin_offsetof(PORT_INFO_2W,pMonitorName)==4,"fx-is5boot PORT_INFO_2W.pMonitorName");
_Static_assert(__builtin_offsetof(PORT_INFO_2W,pDescription)==8,"fx-is5boot PORT_INFO_2W.pDescription");
_Static_assert(__builtin_offsetof(PORT_INFO_2W,fPortType)==12,"fx-is5boot PORT_INFO_2W.fPortType");
_Static_assert(__builtin_offsetof(PORT_INFO_2W,Reserved)==16,"fx-is5boot PORT_INFO_2W.Reserved");
_Static_assert(sizeof(PRINTER_INFO_2A)==84,"G31 PRINTER_INFO_2A size");
_Static_assert(_Alignof(PRINTER_INFO_2A)==4,"G31 PRINTER_INFO_2A alignment");
_Static_assert(__builtin_offsetof(PRINTER_INFO_2A,pServerName)==0,"G31 PRINTER_INFO_2A.pServerName");
_Static_assert(__builtin_offsetof(PRINTER_INFO_2A,pPrinterName)==4,"G31 PRINTER_INFO_2A.pPrinterName");
_Static_assert(__builtin_offsetof(PRINTER_INFO_2A,pShareName)==8,"G31 PRINTER_INFO_2A.pShareName");
_Static_assert(__builtin_offsetof(PRINTER_INFO_2A,pPortName)==12,"G31 PRINTER_INFO_2A.pPortName");
_Static_assert(__builtin_offsetof(PRINTER_INFO_2A,pDriverName)==16,"G31 PRINTER_INFO_2A.pDriverName");
_Static_assert(__builtin_offsetof(PRINTER_INFO_2A,pComment)==20,"G31 PRINTER_INFO_2A.pComment");
_Static_assert(__builtin_offsetof(PRINTER_INFO_2A,pLocation)==24,"G31 PRINTER_INFO_2A.pLocation");
_Static_assert(__builtin_offsetof(PRINTER_INFO_2A,pDevMode)==28,"G31 PRINTER_INFO_2A.pDevMode");
_Static_assert(__builtin_offsetof(PRINTER_INFO_2A,pSepFile)==32,"G31 PRINTER_INFO_2A.pSepFile");
_Static_assert(__builtin_offsetof(PRINTER_INFO_2A,pPrintProcessor)==36,"G31 PRINTER_INFO_2A.pPrintProcessor");
_Static_assert(__builtin_offsetof(PRINTER_INFO_2A,pDatatype)==40,"G31 PRINTER_INFO_2A.pDatatype");
_Static_assert(__builtin_offsetof(PRINTER_INFO_2A,pParameters)==44,"G31 PRINTER_INFO_2A.pParameters");
_Static_assert(__builtin_offsetof(PRINTER_INFO_2A,pSecurityDescriptor)==48,"G31 PRINTER_INFO_2A.pSecurityDescriptor");
_Static_assert(__builtin_offsetof(PRINTER_INFO_2A,Attributes)==52,"G31 PRINTER_INFO_2A.Attributes");
_Static_assert(__builtin_offsetof(PRINTER_INFO_2A,Priority)==56,"G31 PRINTER_INFO_2A.Priority");
_Static_assert(__builtin_offsetof(PRINTER_INFO_2A,DefaultPriority)==60,"G31 PRINTER_INFO_2A.DefaultPriority");
_Static_assert(__builtin_offsetof(PRINTER_INFO_2A,StartTime)==64,"G31 PRINTER_INFO_2A.StartTime");
_Static_assert(__builtin_offsetof(PRINTER_INFO_2A,UntilTime)==68,"G31 PRINTER_INFO_2A.UntilTime");
_Static_assert(__builtin_offsetof(PRINTER_INFO_2A,Status)==72,"G31 PRINTER_INFO_2A.Status");
_Static_assert(__builtin_offsetof(PRINTER_INFO_2A,cJobs)==76,"G31 PRINTER_INFO_2A.cJobs");
_Static_assert(__builtin_offsetof(PRINTER_INFO_2A,AveragePPM)==80,"G31 PRINTER_INFO_2A.AveragePPM");
_Static_assert(sizeof(JOB_INFO_1A)==64,"G31 JOB_INFO_1A size");
_Static_assert(_Alignof(JOB_INFO_1A)==4,"G31 JOB_INFO_1A alignment");
_Static_assert(__builtin_offsetof(JOB_INFO_1A,JobId)==0,"G31 JOB_INFO_1A.JobId");
_Static_assert(__builtin_offsetof(JOB_INFO_1A,pPrinterName)==4,"G31 JOB_INFO_1A.pPrinterName");
_Static_assert(__builtin_offsetof(JOB_INFO_1A,pMachineName)==8,"G31 JOB_INFO_1A.pMachineName");
_Static_assert(__builtin_offsetof(JOB_INFO_1A,pUserName)==12,"G31 JOB_INFO_1A.pUserName");
_Static_assert(__builtin_offsetof(JOB_INFO_1A,pDocument)==16,"G31 JOB_INFO_1A.pDocument");
_Static_assert(__builtin_offsetof(JOB_INFO_1A,pDatatype)==20,"G31 JOB_INFO_1A.pDatatype");
_Static_assert(__builtin_offsetof(JOB_INFO_1A,pStatus)==24,"G31 JOB_INFO_1A.pStatus");
_Static_assert(__builtin_offsetof(JOB_INFO_1A,Status)==28,"G31 JOB_INFO_1A.Status");
_Static_assert(__builtin_offsetof(JOB_INFO_1A,Priority)==32,"G31 JOB_INFO_1A.Priority");
_Static_assert(__builtin_offsetof(JOB_INFO_1A,Position)==36,"G31 JOB_INFO_1A.Position");
_Static_assert(__builtin_offsetof(JOB_INFO_1A,TotalPages)==40,"G31 JOB_INFO_1A.TotalPages");
_Static_assert(__builtin_offsetof(JOB_INFO_1A,PagesPrinted)==44,"G31 JOB_INFO_1A.PagesPrinted");
_Static_assert(__builtin_offsetof(JOB_INFO_1A,Submitted)==48,"G31 JOB_INFO_1A.Submitted");
_Static_assert(sizeof(PRINTER_INFO_2W)==84,"G31 PRINTER_INFO_2W size");
_Static_assert(_Alignof(PRINTER_INFO_2W)==4,"G31 PRINTER_INFO_2W alignment");
_Static_assert(__builtin_offsetof(PRINTER_INFO_2W,pServerName)==0,"G31 PRINTER_INFO_2W.pServerName");
_Static_assert(__builtin_offsetof(PRINTER_INFO_2W,pPrinterName)==4,"G31 PRINTER_INFO_2W.pPrinterName");
_Static_assert(__builtin_offsetof(PRINTER_INFO_2W,pShareName)==8,"G31 PRINTER_INFO_2W.pShareName");
_Static_assert(__builtin_offsetof(PRINTER_INFO_2W,pPortName)==12,"G31 PRINTER_INFO_2W.pPortName");
_Static_assert(__builtin_offsetof(PRINTER_INFO_2W,pDriverName)==16,"G31 PRINTER_INFO_2W.pDriverName");
_Static_assert(__builtin_offsetof(PRINTER_INFO_2W,pComment)==20,"G31 PRINTER_INFO_2W.pComment");
_Static_assert(__builtin_offsetof(PRINTER_INFO_2W,pLocation)==24,"G31 PRINTER_INFO_2W.pLocation");
_Static_assert(__builtin_offsetof(PRINTER_INFO_2W,pDevMode)==28,"G31 PRINTER_INFO_2W.pDevMode");
_Static_assert(__builtin_offsetof(PRINTER_INFO_2W,pSepFile)==32,"G31 PRINTER_INFO_2W.pSepFile");
_Static_assert(__builtin_offsetof(PRINTER_INFO_2W,pPrintProcessor)==36,"G31 PRINTER_INFO_2W.pPrintProcessor");
_Static_assert(__builtin_offsetof(PRINTER_INFO_2W,pDatatype)==40,"G31 PRINTER_INFO_2W.pDatatype");
_Static_assert(__builtin_offsetof(PRINTER_INFO_2W,pParameters)==44,"G31 PRINTER_INFO_2W.pParameters");
_Static_assert(__builtin_offsetof(PRINTER_INFO_2W,pSecurityDescriptor)==48,"G31 PRINTER_INFO_2W.pSecurityDescriptor");
_Static_assert(__builtin_offsetof(PRINTER_INFO_2W,Attributes)==52,"G31 PRINTER_INFO_2W.Attributes");
_Static_assert(__builtin_offsetof(PRINTER_INFO_2W,Priority)==56,"G31 PRINTER_INFO_2W.Priority");
_Static_assert(__builtin_offsetof(PRINTER_INFO_2W,DefaultPriority)==60,"G31 PRINTER_INFO_2W.DefaultPriority");
_Static_assert(__builtin_offsetof(PRINTER_INFO_2W,StartTime)==64,"G31 PRINTER_INFO_2W.StartTime");
_Static_assert(__builtin_offsetof(PRINTER_INFO_2W,UntilTime)==68,"G31 PRINTER_INFO_2W.UntilTime");
_Static_assert(__builtin_offsetof(PRINTER_INFO_2W,Status)==72,"G31 PRINTER_INFO_2W.Status");
_Static_assert(__builtin_offsetof(PRINTER_INFO_2W,cJobs)==76,"G31 PRINTER_INFO_2W.cJobs");
_Static_assert(__builtin_offsetof(PRINTER_INFO_2W,AveragePPM)==80,"G31 PRINTER_INFO_2W.AveragePPM");
_Static_assert(sizeof(JOB_INFO_1W)==64,"G31 JOB_INFO_1W size");
_Static_assert(_Alignof(JOB_INFO_1W)==4,"G31 JOB_INFO_1W alignment");
_Static_assert(__builtin_offsetof(JOB_INFO_1W,JobId)==0,"G31 JOB_INFO_1W.JobId");
_Static_assert(__builtin_offsetof(JOB_INFO_1W,pPrinterName)==4,"G31 JOB_INFO_1W.pPrinterName");
_Static_assert(__builtin_offsetof(JOB_INFO_1W,pMachineName)==8,"G31 JOB_INFO_1W.pMachineName");
_Static_assert(__builtin_offsetof(JOB_INFO_1W,pUserName)==12,"G31 JOB_INFO_1W.pUserName");
_Static_assert(__builtin_offsetof(JOB_INFO_1W,pDocument)==16,"G31 JOB_INFO_1W.pDocument");
_Static_assert(__builtin_offsetof(JOB_INFO_1W,pDatatype)==20,"G31 JOB_INFO_1W.pDatatype");
_Static_assert(__builtin_offsetof(JOB_INFO_1W,pStatus)==24,"G31 JOB_INFO_1W.pStatus");
_Static_assert(__builtin_offsetof(JOB_INFO_1W,Status)==28,"G31 JOB_INFO_1W.Status");
_Static_assert(__builtin_offsetof(JOB_INFO_1W,Priority)==32,"G31 JOB_INFO_1W.Priority");
_Static_assert(__builtin_offsetof(JOB_INFO_1W,Position)==36,"G31 JOB_INFO_1W.Position");
_Static_assert(__builtin_offsetof(JOB_INFO_1W,TotalPages)==40,"G31 JOB_INFO_1W.TotalPages");
_Static_assert(__builtin_offsetof(JOB_INFO_1W,PagesPrinted)==44,"G31 JOB_INFO_1W.PagesPrinted");
_Static_assert(__builtin_offsetof(JOB_INFO_1W,Submitted)==48,"G31 JOB_INFO_1W.Submitted");
/* f5-19b (fx-bc-w16rt): the Win16 host's kernel records, P1 of the Win16 contract. */
#include <ciuki/w32_win16.h>
_Static_assert(W32_LDT==0x10fu && W32_WIN16==0x110u,"f5-19b operations");
_Static_assert(W32_LDT_CREATE==1 && W32_LDT_ALLOC==2 && W32_LDT_FREE==3 && W32_LDT_SET==4 && W32_LDT_GET==5,"f5-19b LDT actions");
_Static_assert(W32_W16_RUN==1 && W32_W16_EXCEPTION==1 && W32_W16_SYSCALL_GATE==2 && W32_W16_STALE_FRAME==3,"f5-19b RUN action and events");
_Static_assert(sizeof(struct ciuki_w32_ldt_args)==40,"f5-19b ldt args size");
_Static_assert(_Alignof(struct ciuki_w32_ldt_args)==4,"f5-19b ldt args alignment");
_Static_assert(__builtin_offsetof(struct ciuki_w32_ldt_args,header)==0,"f5-19b ldt_args.header");
_Static_assert(__builtin_offsetof(struct ciuki_w32_ldt_args,action)==16,"f5-19b ldt_args.action");
_Static_assert(__builtin_offsetof(struct ciuki_w32_ldt_args,selector)==20,"f5-19b ldt_args.selector");
_Static_assert(__builtin_offsetof(struct ciuki_w32_ldt_args,count)==24,"f5-19b ldt_args.count");
_Static_assert(__builtin_offsetof(struct ciuki_w32_ldt_args,low)==28,"f5-19b ldt_args.low");
_Static_assert(__builtin_offsetof(struct ciuki_w32_ldt_args,high)==32,"f5-19b ldt_args.high");
_Static_assert(__builtin_offsetof(struct ciuki_w32_ldt_args,error)==36,"f5-19b ldt_args.error");
_Static_assert(sizeof(struct ciuki_w32_win16_args)==92,"f5-19b win16 args size");
_Static_assert(_Alignof(struct ciuki_w32_win16_args)==4,"f5-19b win16 args alignment");
_Static_assert(__builtin_offsetof(struct ciuki_w32_win16_args,header)==0,"f5-19b win16_args.header");
_Static_assert(__builtin_offsetof(struct ciuki_w32_win16_args,action)==16,"f5-19b win16_args.action");
_Static_assert(__builtin_offsetof(struct ciuki_w32_win16_args,eax)==20,"f5-19b win16_args.eax");
_Static_assert(__builtin_offsetof(struct ciuki_w32_win16_args,ebx)==24,"f5-19b win16_args.ebx");
_Static_assert(__builtin_offsetof(struct ciuki_w32_win16_args,ecx)==28,"f5-19b win16_args.ecx");
_Static_assert(__builtin_offsetof(struct ciuki_w32_win16_args,edx)==32,"f5-19b win16_args.edx");
_Static_assert(__builtin_offsetof(struct ciuki_w32_win16_args,esi)==36,"f5-19b win16_args.esi");
_Static_assert(__builtin_offsetof(struct ciuki_w32_win16_args,edi)==40,"f5-19b win16_args.edi");
_Static_assert(__builtin_offsetof(struct ciuki_w32_win16_args,ebp)==44,"f5-19b win16_args.ebp");
_Static_assert(__builtin_offsetof(struct ciuki_w32_win16_args,esp)==48,"f5-19b win16_args.esp");
_Static_assert(__builtin_offsetof(struct ciuki_w32_win16_args,eip)==52,"f5-19b win16_args.eip");
_Static_assert(__builtin_offsetof(struct ciuki_w32_win16_args,eflags)==56,"f5-19b win16_args.eflags");
_Static_assert(__builtin_offsetof(struct ciuki_w32_win16_args,cs)==60,"f5-19b win16_args.cs");
_Static_assert(__builtin_offsetof(struct ciuki_w32_win16_args,ss)==62,"f5-19b win16_args.ss");
_Static_assert(__builtin_offsetof(struct ciuki_w32_win16_args,ds)==64,"f5-19b win16_args.ds");
_Static_assert(__builtin_offsetof(struct ciuki_w32_win16_args,es)==66,"f5-19b win16_args.es");
_Static_assert(__builtin_offsetof(struct ciuki_w32_win16_args,fs)==68,"f5-19b win16_args.fs");
_Static_assert(__builtin_offsetof(struct ciuki_w32_win16_args,gs)==70,"f5-19b win16_args.gs");
_Static_assert(__builtin_offsetof(struct ciuki_w32_win16_args,event)==72,"f5-19b win16_args.event");
_Static_assert(__builtin_offsetof(struct ciuki_w32_win16_args,vector)==76,"f5-19b win16_args.vector");
_Static_assert(__builtin_offsetof(struct ciuki_w32_win16_args,error_code)==80,"f5-19b win16_args.error_code");
_Static_assert(__builtin_offsetof(struct ciuki_w32_win16_args,address)==84,"f5-19b win16_args.address");
_Static_assert(__builtin_offsetof(struct ciuki_w32_win16_args,error)==88,"f5-19b win16_args.error");
_Static_assert(sizeof(struct ciuki_w32_win16_fault)==64,"f5-19b win16 fault size");
_Static_assert(_Alignof(struct ciuki_w32_win16_fault)==4,"f5-19b win16 fault alignment");
_Static_assert(__builtin_offsetof(struct ciuki_w32_win16_fault,version)==0,"f5-19b win16_fault.version");
_Static_assert(__builtin_offsetof(struct ciuki_w32_win16_fault,vector)==4,"f5-19b win16_fault.vector");
_Static_assert(__builtin_offsetof(struct ciuki_w32_win16_fault,error_code)==8,"f5-19b win16_fault.error_code");
_Static_assert(__builtin_offsetof(struct ciuki_w32_win16_fault,address)==12,"f5-19b win16_fault.address");
_Static_assert(__builtin_offsetof(struct ciuki_w32_win16_fault,cs)==16,"f5-19b win16_fault.cs");
_Static_assert(__builtin_offsetof(struct ciuki_w32_win16_fault,ip)==18,"f5-19b win16_fault.ip");
_Static_assert(__builtin_offsetof(struct ciuki_w32_win16_fault,ss)==20,"f5-19b win16_fault.ss");
_Static_assert(__builtin_offsetof(struct ciuki_w32_win16_fault,sp)==22,"f5-19b win16_fault.sp");
_Static_assert(__builtin_offsetof(struct ciuki_w32_win16_fault,ds)==24,"f5-19b win16_fault.ds");
_Static_assert(__builtin_offsetof(struct ciuki_w32_win16_fault,es)==26,"f5-19b win16_fault.es");
_Static_assert(__builtin_offsetof(struct ciuki_w32_win16_fault,module)==28,"f5-19b win16_fault.module");
_Static_assert(sizeof(((struct ciuki_w32_win16_fault *)0)->module)==9,"f5-19b win16_fault module extent");
_Static_assert(__builtin_offsetof(struct ciuki_w32_win16_fault,segment)==37,"f5-19b win16_fault.segment");
_Static_assert(__builtin_offsetof(struct ciuki_w32_win16_fault,thunk_ordinal)==38,"f5-19b win16_fault.thunk_ordinal");
_Static_assert(__builtin_offsetof(struct ciuki_w32_win16_fault,thunk_module)==40,"f5-19b win16_fault.thunk_module");
_Static_assert(__builtin_offsetof(struct ciuki_w32_win16_fault,reserved)==49,"f5-19b win16_fault.reserved");
_Static_assert(sizeof(((struct ciuki_w32_win16_fault *)0)->reserved)==7,"f5-19b win16_fault reserved extent");
_Static_assert(__builtin_offsetof(struct ciuki_w32_win16_fault,group)==56,"f5-19b win16_fault.group");
_Static_assert(__builtin_offsetof(struct ciuki_w32_win16_fault,generation)==60,"f5-19b win16_fault.generation");
_Static_assert(W32_LDT_CAPACITY_MIN==16u && W32_LDT_CAPACITY_DEFAULT==1024u && W32_LDT_CAPACITY_MAX==8192u && W32_LDT_RUN_MAX==256u,"f5-19b LDT bounds");
_Static_assert(W32_WIN16_THREADS_MAX==32u,"f5-19b host thread limit");
_Static_assert(W32_WIN16_FLAGS==0x40dd5u,"f5-19b RUN flag mask");
/* f5-19b (fx-bc-w16rt): the Win16 runtime records of sdk/win16/rt/abi16.h (frozen
 * wave 0, P4/P9) and rt16.h, fixed-width, one field per line. */
#include "../../sdk/win16/rt/rt16.h"
_Static_assert(sizeof(struct w16_instancedata)==16,"f5-19b w16_instancedata size");
_Static_assert(_Alignof(struct w16_instancedata)==2,"f5-19b w16_instancedata alignment");
_Static_assert(__builtin_offsetof(struct w16_instancedata,null_word)==0,"f5-19b w16_instancedata.null_word");
_Static_assert(__builtin_offsetof(struct w16_instancedata,old_ss)==2,"f5-19b w16_instancedata.old_ss");
_Static_assert(__builtin_offsetof(struct w16_instancedata,old_sp)==4,"f5-19b w16_instancedata.old_sp");
_Static_assert(__builtin_offsetof(struct w16_instancedata,local_heap)==6,"f5-19b w16_instancedata.local_heap");
_Static_assert(__builtin_offsetof(struct w16_instancedata,atom_table)==8,"f5-19b w16_instancedata.atom_table");
_Static_assert(__builtin_offsetof(struct w16_instancedata,stack_top)==10,"f5-19b w16_instancedata.stack_top");
_Static_assert(__builtin_offsetof(struct w16_instancedata,stack_min)==12,"f5-19b w16_instancedata.stack_min");
_Static_assert(__builtin_offsetof(struct w16_instancedata,stack_bottom)==14,"f5-19b w16_instancedata.stack_bottom");
_Static_assert(sizeof(struct w16_regs)==48,"f5-19b w16_regs size");
_Static_assert(_Alignof(struct w16_regs)==4,"f5-19b w16_regs alignment");
_Static_assert(__builtin_offsetof(struct w16_regs,eax)==0,"f5-19b w16_regs.eax");
_Static_assert(__builtin_offsetof(struct w16_regs,ebx)==4,"f5-19b w16_regs.ebx");
_Static_assert(__builtin_offsetof(struct w16_regs,ecx)==8,"f5-19b w16_regs.ecx");
_Static_assert(__builtin_offsetof(struct w16_regs,edx)==12,"f5-19b w16_regs.edx");
_Static_assert(__builtin_offsetof(struct w16_regs,esi)==16,"f5-19b w16_regs.esi");
_Static_assert(__builtin_offsetof(struct w16_regs,edi)==20,"f5-19b w16_regs.edi");
_Static_assert(__builtin_offsetof(struct w16_regs,ebp)==24,"f5-19b w16_regs.ebp");
_Static_assert(__builtin_offsetof(struct w16_regs,esp)==28,"f5-19b w16_regs.esp");
_Static_assert(__builtin_offsetof(struct w16_regs,cs)==32,"f5-19b w16_regs.cs");
_Static_assert(__builtin_offsetof(struct w16_regs,ss)==34,"f5-19b w16_regs.ss");
_Static_assert(__builtin_offsetof(struct w16_regs,ds)==36,"f5-19b w16_regs.ds");
_Static_assert(__builtin_offsetof(struct w16_regs,es)==38,"f5-19b w16_regs.es");
_Static_assert(__builtin_offsetof(struct w16_regs,fs)==40,"f5-19b w16_regs.fs");
_Static_assert(__builtin_offsetof(struct w16_regs,gs)==42,"f5-19b w16_regs.gs");
_Static_assert(__builtin_offsetof(struct w16_regs,ip)==44,"f5-19b w16_regs.ip");
_Static_assert(__builtin_offsetof(struct w16_regs,flags)==46,"f5-19b w16_regs.flags");
_Static_assert(sizeof(struct w16_proc_thunk)==8,"f5-19b w16_proc_thunk size");
_Static_assert(_Alignof(struct w16_proc_thunk)==1,"f5-19b w16_proc_thunk alignment");
_Static_assert(__builtin_offsetof(struct w16_proc_thunk,mov_ax)==0,"f5-19b w16_proc_thunk.mov_ax");
_Static_assert(__builtin_offsetof(struct w16_proc_thunk,sel_lo)==1,"f5-19b w16_proc_thunk.sel_lo");
_Static_assert(__builtin_offsetof(struct w16_proc_thunk,sel_hi)==2,"f5-19b w16_proc_thunk.sel_hi");
_Static_assert(__builtin_offsetof(struct w16_proc_thunk,jmp_far)==3,"f5-19b w16_proc_thunk.jmp_far");
_Static_assert(__builtin_offsetof(struct w16_proc_thunk,off_lo)==4,"f5-19b w16_proc_thunk.off_lo");
_Static_assert(__builtin_offsetof(struct w16_proc_thunk,off_hi)==5,"f5-19b w16_proc_thunk.off_hi");
_Static_assert(__builtin_offsetof(struct w16_proc_thunk,seg_lo)==6,"f5-19b w16_proc_thunk.seg_lo");
_Static_assert(__builtin_offsetof(struct w16_proc_thunk,seg_hi)==7,"f5-19b w16_proc_thunk.seg_hi");
_Static_assert(sizeof(struct w16_stub_bytes)==4,"f5-19b w16_stub_bytes size");
_Static_assert(_Alignof(struct w16_stub_bytes)==1,"f5-19b w16_stub_bytes alignment");
_Static_assert(__builtin_offsetof(struct w16_stub_bytes,int_opcode)==0,"f5-19b w16_stub_bytes.int_opcode");
_Static_assert(__builtin_offsetof(struct w16_stub_bytes,vector)==1,"f5-19b w16_stub_bytes.vector");
_Static_assert(__builtin_offsetof(struct w16_stub_bytes,fill0)==2,"f5-19b w16_stub_bytes.fill0");
_Static_assert(__builtin_offsetof(struct w16_stub_bytes,fill1)==3,"f5-19b w16_stub_bytes.fill1");
_Static_assert(sizeof(struct w16_callback_type)==4,"f5-19b w16_callback_type size");
_Static_assert(_Alignof(struct w16_callback_type)==1,"f5-19b w16_callback_type alignment");
_Static_assert(__builtin_offsetof(struct w16_callback_type,kind)==0,"f5-19b w16_callback_type.kind");
_Static_assert(__builtin_offsetof(struct w16_callback_type,arg_words)==1,"f5-19b w16_callback_type.arg_words");
_Static_assert(__builtin_offsetof(struct w16_callback_type,returns)==2,"f5-19b w16_callback_type.returns");
_Static_assert(__builtin_offsetof(struct w16_callback_type,reserved)==3,"f5-19b w16_callback_type.reserved");
_Static_assert(sizeof(struct w16_callback_frame)==40,"f5-19b w16_callback_frame size");
_Static_assert(_Alignof(struct w16_callback_frame)==4,"f5-19b w16_callback_frame alignment");
_Static_assert(__builtin_offsetof(struct w16_callback_frame,words)==0,"f5-19b w16_callback_frame.words");
_Static_assert(__builtin_offsetof(struct w16_callback_frame,count)==32,"f5-19b w16_callback_frame.count");
_Static_assert(__builtin_offsetof(struct w16_callback_frame,returns)==33,"f5-19b w16_callback_frame.returns");
_Static_assert(__builtin_offsetof(struct w16_callback_frame,kind)==34,"f5-19b w16_callback_frame.kind");
_Static_assert(__builtin_offsetof(struct w16_callback_frame,reserved)==35,"f5-19b w16_callback_frame.reserved");
_Static_assert(__builtin_offsetof(struct w16_callback_frame,target)==36,"f5-19b w16_callback_frame.target");
_Static_assert(sizeof(struct w16_callback_level)==24,"f5-19b w16_callback_level size");
_Static_assert(_Alignof(struct w16_callback_level)==4,"f5-19b w16_callback_level alignment");
_Static_assert(__builtin_offsetof(struct w16_callback_level,ss)==0,"f5-19b w16_callback_level.ss");
_Static_assert(__builtin_offsetof(struct w16_callback_level,sp)==2,"f5-19b w16_callback_level.sp");
_Static_assert(__builtin_offsetof(struct w16_callback_level,depth)==4,"f5-19b w16_callback_level.depth");
_Static_assert(__builtin_offsetof(struct w16_callback_level,kind)==6,"f5-19b w16_callback_level.kind");
_Static_assert(__builtin_offsetof(struct w16_callback_level,flat_frame)==8,"f5-19b w16_callback_level.flat_frame");
_Static_assert(__builtin_offsetof(struct w16_callback_level,ax)==12,"f5-19b w16_callback_level.ax");
_Static_assert(__builtin_offsetof(struct w16_callback_level,dx)==16,"f5-19b w16_callback_level.dx");
_Static_assert(__builtin_offsetof(struct w16_callback_level,escaped)==20,"f5-19b w16_callback_level.escaped");
_Static_assert(sizeof(struct w16_selector)==16,"f5-19b w16_selector size");
_Static_assert(_Alignof(struct w16_selector)==4,"f5-19b w16_selector alignment");
_Static_assert(__builtin_offsetof(struct w16_selector,base)==0,"f5-19b w16_selector.base");
_Static_assert(__builtin_offsetof(struct w16_selector,bytes)==4,"f5-19b w16_selector.bytes");
_Static_assert(__builtin_offsetof(struct w16_selector,owner)==8,"f5-19b w16_selector.owner");
_Static_assert(__builtin_offsetof(struct w16_selector,kind)==10,"f5-19b w16_selector.kind");
_Static_assert(__builtin_offsetof(struct w16_selector,flags)==11,"f5-19b w16_selector.flags");
_Static_assert(__builtin_offsetof(struct w16_selector,run)==12,"f5-19b w16_selector.run");
_Static_assert(__builtin_offsetof(struct w16_selector,alias_of)==14,"f5-19b w16_selector.alias_of");
_Static_assert(sizeof(struct w16_token)==4,"f5-19b w16_token size");
_Static_assert(_Alignof(struct w16_token)==2,"f5-19b w16_token alignment");
_Static_assert(__builtin_offsetof(struct w16_token,owner)==0,"f5-19b w16_token.owner");
_Static_assert(__builtin_offsetof(struct w16_token,generation)==2,"f5-19b w16_token.generation");
_Static_assert(sizeof(struct w16_dos_state)==54,"f5-19b w16_dos_state size");
_Static_assert(_Alignof(struct w16_dos_state)==2,"f5-19b w16_dos_state alignment");
_Static_assert(__builtin_offsetof(struct w16_dos_state,psp)==0,"f5-19b w16_dos_state.psp");
_Static_assert(__builtin_offsetof(struct w16_dos_state,environment)==2,"f5-19b w16_dos_state.environment");
_Static_assert(__builtin_offsetof(struct w16_dos_state,dta_seg)==4,"f5-19b w16_dos_state.dta_seg");
_Static_assert(__builtin_offsetof(struct w16_dos_state,dta_off)==6,"f5-19b w16_dos_state.dta_off");
_Static_assert(__builtin_offsetof(struct w16_dos_state,drive)==8,"f5-19b w16_dos_state.drive");
_Static_assert(__builtin_offsetof(struct w16_dos_state,handles)==9,"f5-19b w16_dos_state.handles");
_Static_assert(__builtin_offsetof(struct w16_dos_state,extended_error)==10,"f5-19b w16_dos_state.extended_error");
_Static_assert(__builtin_offsetof(struct w16_dos_state,error_class)==12,"f5-19b w16_dos_state.error_class");
_Static_assert(__builtin_offsetof(struct w16_dos_state,jft)==14,"f5-19b w16_dos_state.jft");
_Static_assert(sizeof(struct w16_global_block)==24,"f5-19b w16_global_block size");
_Static_assert(_Alignof(struct w16_global_block)==4,"f5-19b w16_global_block alignment");
_Static_assert(__builtin_offsetof(struct w16_global_block,base)==0,"f5-19b w16_global_block.base");
_Static_assert(__builtin_offsetof(struct w16_global_block,bytes)==4,"f5-19b w16_global_block.bytes");
_Static_assert(__builtin_offsetof(struct w16_global_block,handle)==8,"f5-19b w16_global_block.handle");
_Static_assert(__builtin_offsetof(struct w16_global_block,selector)==10,"f5-19b w16_global_block.selector");
_Static_assert(__builtin_offsetof(struct w16_global_block,owner)==12,"f5-19b w16_global_block.owner");
_Static_assert(__builtin_offsetof(struct w16_global_block,flags)==14,"f5-19b w16_global_block.flags");
_Static_assert(__builtin_offsetof(struct w16_global_block,lock_count)==16,"f5-19b w16_global_block.lock_count");
_Static_assert(__builtin_offsetof(struct w16_global_block,page_lock)==17,"f5-19b w16_global_block.page_lock");
_Static_assert(__builtin_offsetof(struct w16_global_block,kind)==18,"f5-19b w16_global_block.kind");
_Static_assert(__builtin_offsetof(struct w16_global_block,reserved)==19,"f5-19b w16_global_block.reserved");
_Static_assert(__builtin_offsetof(struct w16_global_block,arena_paragraph)==20,"f5-19b w16_global_block.arena_paragraph");
_Static_assert(sizeof(struct w16_local_handle)==8,"f5-19b w16_local_handle size");
_Static_assert(_Alignof(struct w16_local_handle)==2,"f5-19b w16_local_handle alignment");
_Static_assert(__builtin_offsetof(struct w16_local_handle,offset)==0,"f5-19b w16_local_handle.offset");
_Static_assert(__builtin_offsetof(struct w16_local_handle,bytes)==2,"f5-19b w16_local_handle.bytes");
_Static_assert(__builtin_offsetof(struct w16_local_handle,flags)==4,"f5-19b w16_local_handle.flags");
_Static_assert(__builtin_offsetof(struct w16_local_handle,lock_count)==6,"f5-19b w16_local_handle.lock_count");
_Static_assert(__builtin_offsetof(struct w16_local_handle,state)==7,"f5-19b w16_local_handle.state");
_Static_assert(sizeof(struct w16_local_entry)==4,"f5-19b w16_local_entry size");
_Static_assert(_Alignof(struct w16_local_entry)==2,"f5-19b w16_local_entry alignment");
_Static_assert(__builtin_offsetof(struct w16_local_entry,addr)==0,"f5-19b w16_local_entry.addr");
_Static_assert(__builtin_offsetof(struct w16_local_entry,flags)==2,"f5-19b w16_local_entry.flags");
_Static_assert(__builtin_offsetof(struct w16_local_entry,lock)==3,"f5-19b w16_local_entry.lock");
_Static_assert(sizeof(struct w16_local_block)==8,"f5-19b w16_local_block size");
_Static_assert(_Alignof(struct w16_local_block)==2,"f5-19b w16_local_block alignment");
_Static_assert(__builtin_offsetof(struct w16_local_block,offset)==0,"f5-19b w16_local_block.offset");
_Static_assert(__builtin_offsetof(struct w16_local_block,bytes)==2,"f5-19b w16_local_block.bytes");
_Static_assert(__builtin_offsetof(struct w16_local_block,handle)==4,"f5-19b w16_local_block.handle");
_Static_assert(__builtin_offsetof(struct w16_local_block,flags)==6,"f5-19b w16_local_block.flags");
_Static_assert(__builtin_offsetof(struct w16_local_block,used)==7,"f5-19b w16_local_block.used");
_Static_assert(W16_VERSION_GETVERSION==0x070a6203u&&W16_VERSION_INT2F_1600==0x0a04u&&W16_WINFLAGS==0x0c29u,"f5-19b D-VER and GetWinFlags");

_Static_assert(W16_ABI_VERSION==2u,"Win16 ABI v2 D/B semantics");

/* Executable host additions: literal wire/API assertions. */
#include "../../sdk/win16/rt/mixed16.h"
#include <w32/user_surface.h>
_Static_assert(W32_WIN16_DOS==0x111u,"next W32_WIN16_DOS");
_Static_assert(W32_W16_DOS_OPEN==1u,"next W32_W16_DOS_OPEN");
_Static_assert(W32_W16_DOS_CALL==2u,"next W32_W16_DOS_CALL");
_Static_assert(W32_W16_DOS_CLOSE==3u,"next W32_W16_DOS_CLOSE");
_Static_assert(W32_REPORT_WIN16_FAULT==7u,"next W32_REPORT_WIN16_FAULT");
/* fx-peimage round 2: the "insert the disk" prompt and W32_COMPAT action 3. */
_Static_assert(W32_REPORT_HARD_ERROR==8u,"fx-peimage W32_REPORT_HARD_ERROR (kind only)");
_Static_assert(W32_REPORT_ANSWER==9u,"fx-peimage W32_REPORT_ANSWER");
_Static_assert(W32_HARD_ERROR_NO_DISK==0xC0000013u,"fx-peimage STATUS_NO_MEDIA_IN_DEVICE");
_Static_assert(W32_HARD_ERROR_WRONG_VOLUME==0xC0000012u,"fx-peimage STATUS_WRONG_VOLUME");
_Static_assert(W32_HARD_ERROR_RETRY==1u,"fx-peimage W32_HARD_ERROR_RETRY");
_Static_assert(W32_HARD_ERROR_CANCEL==2u,"fx-peimage W32_HARD_ERROR_CANCEL");
_Static_assert(W32_COMPAT_ATTRIBUTES==3u,"fx-peimage W32_COMPAT_ATTRIBUTES");
_Static_assert(W32_COMPAT_VERSION_BYTES==2048u,"fx-peimage W32_COMPAT_VERSION_BYTES");
_Static_assert(W32_COMPAT_HAS_VERSION==1u,"fx-peimage W32_COMPAT_HAS_VERSION");
_Static_assert(W32_COMPAT_VERSION_TRUNCATED==2u,"fx-peimage W32_COMPAT_VERSION_TRUNCATED");
/* fx-safedisc round 4: the SafeDisc 2 wrapper attribute and the secdrv shim. */
_Static_assert(W32_COMPAT_SAFEDISC2==4u,"fx-safedisc W32_COMPAT_SAFEDISC2");
_Static_assert(W32_SHIM_COUNT==14u,"fx-safedisc W32_SHIM_COUNT");
_Static_assert(W32_SH_SECDRV==13,"fx-safedisc W32_SH_SECDRV");
_Static_assert(W32_SHIM_BIT(W32_SH_SECDRV)==0x2000u,"fx-safedisc W32_SHIM_BIT(W32_SH_SECDRV)");
/* fx-safedisc round 8: compatibility layers inherited through __COMPAT_LAYER. */
_Static_assert(W32_SHIM_LAYERS==0x2001u,"fx-safedisc W32_SHIM_LAYERS");
_Static_assert(sizeof(struct ciuki_w32_compat)==932,"fx-safedisc ciuki_w32_compat size");
_Static_assert(_Alignof(struct ciuki_w32_compat)==4,"fx-safedisc ciuki_w32_compat align");
_Static_assert(__builtin_offsetof(struct ciuki_w32_compat,mask)==0,"fx-safedisc ciuki_w32_compat.mask");
_Static_assert(__builtin_offsetof(struct ciuki_w32_compat,version)==4,"fx-safedisc ciuki_w32_compat.version");
_Static_assert(__builtin_offsetof(struct ciuki_w32_compat,native_dlls)==32,"fx-safedisc ciuki_w32_compat.native_dlls");
_Static_assert(__builtin_offsetof(struct ciuki_w32_compat,w_exports)==288,"fx-safedisc ciuki_w32_compat.w_exports");
_Static_assert(__builtin_offsetof(struct ciuki_w32_compat,ddraw_importers)==800,"fx-safedisc ciuki_w32_compat.ddraw_importers");
_Static_assert(__builtin_offsetof(struct ciuki_w32_compat,inherited)==928,"fx-safedisc ciuki_w32_compat.inherited");
_Static_assert(sizeof(struct ciuki_w32_compat_attributes)==2072,"fx-peimage ciuki_w32_compat_attributes size");
_Static_assert(_Alignof(struct ciuki_w32_compat_attributes)==4,"fx-peimage ciuki_w32_compat_attributes align");
_Static_assert(__builtin_offsetof(struct ciuki_w32_compat_attributes,flags)==0,"fx-peimage ciuki_w32_compat_attributes.flags");
_Static_assert(__builtin_offsetof(struct ciuki_w32_compat_attributes,file_size)==4,"fx-peimage ciuki_w32_compat_attributes.file_size");
_Static_assert(__builtin_offsetof(struct ciuki_w32_compat_attributes,link_date)==8,"fx-peimage ciuki_w32_compat_attributes.link_date");
_Static_assert(__builtin_offsetof(struct ciuki_w32_compat_attributes,image_size)==12,"fx-peimage ciuki_w32_compat_attributes.image_size");
_Static_assert(__builtin_offsetof(struct ciuki_w32_compat_attributes,pe_checksum)==16,"fx-peimage ciuki_w32_compat_attributes.pe_checksum");
_Static_assert(__builtin_offsetof(struct ciuki_w32_compat_attributes,version_bytes)==20,"fx-peimage ciuki_w32_compat_attributes.version_bytes");
_Static_assert(__builtin_offsetof(struct ciuki_w32_compat_attributes,version)==24,"fx-peimage ciuki_w32_compat_attributes.version");
_Static_assert(NE_POLICY_USE32==2u,"next NE_POLICY_USE32");
_Static_assert(W16_LDR_ALLOW_USE32==2u,"next W16_LDR_ALLOW_USE32");
_Static_assert(W16_SELF_USE32==0x80u,"next W16_SELF_USE32");
_Static_assert(sizeof(struct ciuki_w32_win16_dos_args)==48,"next ciuki_w32_win16_dos_args size");
_Static_assert(_Alignof(struct ciuki_w32_win16_dos_args)==4,"next ciuki_w32_win16_dos_args align");
_Static_assert(__builtin_offsetof(struct ciuki_w32_win16_dos_args,header)==0,"next ciuki_w32_win16_dos_args.header");
_Static_assert(__builtin_offsetof(struct ciuki_w32_win16_dos_args,action)==16,"next ciuki_w32_win16_dos_args.action");
_Static_assert(__builtin_offsetof(struct ciuki_w32_win16_dos_args,psp)==20,"next ciuki_w32_win16_dos_args.psp");
_Static_assert(__builtin_offsetof(struct ciuki_w32_win16_dos_args,backing)==22,"next ciuki_w32_win16_dos_args.backing");
_Static_assert(__builtin_offsetof(struct ciuki_w32_win16_dos_args,ax)==24,"next ciuki_w32_win16_dos_args.ax");
_Static_assert(__builtin_offsetof(struct ciuki_w32_win16_dos_args,bx)==26,"next ciuki_w32_win16_dos_args.bx");
_Static_assert(__builtin_offsetof(struct ciuki_w32_win16_dos_args,cx)==28,"next ciuki_w32_win16_dos_args.cx");
_Static_assert(__builtin_offsetof(struct ciuki_w32_win16_dos_args,dx)==30,"next ciuki_w32_win16_dos_args.dx");
_Static_assert(__builtin_offsetof(struct ciuki_w32_win16_dos_args,ds)==32,"next ciuki_w32_win16_dos_args.ds");
_Static_assert(__builtin_offsetof(struct ciuki_w32_win16_dos_args,es)==34,"next ciuki_w32_win16_dos_args.es");
_Static_assert(__builtin_offsetof(struct ciuki_w32_win16_dos_args,si)==36,"next ciuki_w32_win16_dos_args.si");
_Static_assert(__builtin_offsetof(struct ciuki_w32_win16_dos_args,di)==38,"next ciuki_w32_win16_dos_args.di");
_Static_assert(__builtin_offsetof(struct ciuki_w32_win16_dos_args,bp)==40,"next ciuki_w32_win16_dos_args.bp");
_Static_assert(__builtin_offsetof(struct ciuki_w32_win16_dos_args,flags)==42,"next ciuki_w32_win16_dos_args.flags");
_Static_assert(__builtin_offsetof(struct ciuki_w32_win16_dos_args,error)==44,"next ciuki_w32_win16_dos_args.error");
_Static_assert(sizeof(struct w16_address32)==8,"next w16_address32 size");
_Static_assert(_Alignof(struct w16_address32)==4,"next w16_address32 align");
_Static_assert(__builtin_offsetof(struct w16_address32,offset)==0,"next w16_address32.offset");
_Static_assert(__builtin_offsetof(struct w16_address32,selector)==4,"next w16_address32.selector");
_Static_assert(__builtin_offsetof(struct w16_address32,reserved)==6,"next w16_address32.reserved");
_Static_assert(sizeof(struct u32_wait_hooks)==12,"next u32_wait_hooks size");
_Static_assert(_Alignof(struct u32_wait_hooks)==4,"next u32_wait_hooks align");
_Static_assert(__builtin_offsetof(struct u32_wait_hooks,version)==0,"next u32_wait_hooks.version");
_Static_assert(__builtin_offsetof(struct u32_wait_hooks,before_block)==4,"next u32_wait_hooks.before_block");
_Static_assert(__builtin_offsetof(struct u32_wait_hooks,after_block)==8,"next u32_wait_hooks.after_block");
#endif



/* fx-bc w32a: Win98 UI records, independently extracted from Wine 10.0
 * include/{richedit,prsht}.h for i686. Every exposed field is checked. */
#define HFONT UI_HFONT
#include "../../sdk/win32/include/w32/richedit.h"
#include "../../sdk/win32/include/w32/propsheet.h"
#undef HFONT
_Static_assert(SF_TEXT == 1u,"fx-bc SF_TEXT");
_Static_assert(SF_RTF == 2u,"fx-bc SF_RTF");
_Static_assert(SF_RTFNOOBJS == 3u,"fx-bc SF_RTFNOOBJS");
_Static_assert(SF_UNICODE == 16u,"fx-bc SF_UNICODE");
_Static_assert(SFF_SELECTION == 32768u,"fx-bc SFF_SELECTION");
_Static_assert(SFF_PLAINRTF == 16384u,"fx-bc SFF_PLAINRTF");
_Static_assert(SCF_SELECTION == 1u,"fx-bc SCF_SELECTION");
_Static_assert(SCF_WORD == 2u,"fx-bc SCF_WORD");
_Static_assert(SCF_ALL == 4u,"fx-bc SCF_ALL");
_Static_assert(CFM_BOLD == 1u,"fx-bc CFM_BOLD");
_Static_assert(CFM_ITALIC == 2u,"fx-bc CFM_ITALIC");
_Static_assert(CFM_UNDERLINE == 4u,"fx-bc CFM_UNDERLINE");
_Static_assert(CFM_STRIKEOUT == 8u,"fx-bc CFM_STRIKEOUT");
_Static_assert(CFM_PROTECTED == 16u,"fx-bc CFM_PROTECTED");
_Static_assert(CFM_LINK == 32u,"fx-bc CFM_LINK");
_Static_assert(CFM_SIZE == 2147483648u,"fx-bc CFM_SIZE");
_Static_assert(CFM_COLOR == 1073741824u,"fx-bc CFM_COLOR");
_Static_assert(CFM_FACE == 536870912u,"fx-bc CFM_FACE");
_Static_assert(CFM_OFFSET == 268435456u,"fx-bc CFM_OFFSET");
_Static_assert(CFM_CHARSET == 134217728u,"fx-bc CFM_CHARSET");
_Static_assert(CFE_BOLD == 1u,"fx-bc CFE_BOLD");
_Static_assert(CFE_ITALIC == 2u,"fx-bc CFE_ITALIC");
_Static_assert(CFE_UNDERLINE == 4u,"fx-bc CFE_UNDERLINE");
_Static_assert(CFE_STRIKEOUT == 8u,"fx-bc CFE_STRIKEOUT");
_Static_assert(CFE_PROTECTED == 16u,"fx-bc CFE_PROTECTED");
_Static_assert(CFE_LINK == 32u,"fx-bc CFE_LINK");
_Static_assert(CFE_AUTOCOLOR == 1073741824u,"fx-bc CFE_AUTOCOLOR");
_Static_assert(PFM_STARTINDENT == 1u,"fx-bc PFM_STARTINDENT");
_Static_assert(PFM_RIGHTINDENT == 2u,"fx-bc PFM_RIGHTINDENT");
_Static_assert(PFM_OFFSET == 4u,"fx-bc PFM_OFFSET");
_Static_assert(PFM_ALIGNMENT == 8u,"fx-bc PFM_ALIGNMENT");
_Static_assert(PFM_TABSTOPS == 16u,"fx-bc PFM_TABSTOPS");
_Static_assert(PFM_NUMBERING == 32u,"fx-bc PFM_NUMBERING");
_Static_assert(PFA_LEFT == 1u,"fx-bc PFA_LEFT");
_Static_assert(PFA_RIGHT == 2u,"fx-bc PFA_RIGHT");
_Static_assert(PFA_CENTER == 3u,"fx-bc PFA_CENTER");
_Static_assert(PFA_JUSTIFY == 4u,"fx-bc PFA_JUSTIFY");
_Static_assert(PFN_BULLET == 1u,"fx-bc PFN_BULLET");
_Static_assert(EN_SELCHANGE == 1794u,"fx-bc EN_SELCHANGE");
_Static_assert(ENM_CHANGE == 1u,"fx-bc ENM_CHANGE");
_Static_assert(ENM_UPDATE == 2u,"fx-bc ENM_UPDATE");
_Static_assert(ENM_SCROLL == 4u,"fx-bc ENM_SCROLL");
_Static_assert(ENM_SCROLLEVENTS == 8u,"fx-bc ENM_SCROLLEVENTS");
_Static_assert(ENM_KEYEVENTS == 65536u,"fx-bc ENM_KEYEVENTS");
_Static_assert(ENM_MOUSEEVENTS == 131072u,"fx-bc ENM_MOUSEEVENTS");
_Static_assert(ENM_REQUESTRESIZE == 262144u,"fx-bc ENM_REQUESTRESIZE");
_Static_assert(ENM_SELCHANGE == 524288u,"fx-bc ENM_SELCHANGE");
_Static_assert(ENM_PROTECTED == 2097152u,"fx-bc ENM_PROTECTED");
_Static_assert(ENM_LINK == 67108864u,"fx-bc ENM_LINK");
_Static_assert(EN_MSGFILTER == 1792u,"fx-bc EN_MSGFILTER");
_Static_assert(EN_REQUESTRESIZE == 1793u,"fx-bc EN_REQUESTRESIZE");
_Static_assert(EN_PROTECTED == 1796u,"fx-bc EN_PROTECTED");
_Static_assert(EN_LINK == 1803u,"fx-bc EN_LINK");
_Static_assert(ECO_AUTOWORDSELECTION == 1u,"fx-bc ECO_AUTOWORDSELECTION");
_Static_assert(ECO_AUTOVSCROLL == 64u,"fx-bc ECO_AUTOVSCROLL");
_Static_assert(ECO_AUTOHSCROLL == 128u,"fx-bc ECO_AUTOHSCROLL");
_Static_assert(ECO_NOHIDESEL == 256u,"fx-bc ECO_NOHIDESEL");
_Static_assert(ECO_READONLY == 2048u,"fx-bc ECO_READONLY");
_Static_assert(ECO_WANTRETURN == 4096u,"fx-bc ECO_WANTRETURN");
_Static_assert(ECOOP_SET == 1u,"fx-bc ECOOP_SET");
_Static_assert(ECOOP_OR == 2u,"fx-bc ECOOP_OR");
_Static_assert(ECOOP_AND == 3u,"fx-bc ECOOP_AND");
_Static_assert(ECOOP_XOR == 4u,"fx-bc ECOOP_XOR");
_Static_assert(FR_DOWN == 1u,"fx-bc FR_DOWN");
_Static_assert(FR_WHOLEWORD == 2u,"fx-bc FR_WHOLEWORD");
_Static_assert(FR_MATCHCASE == 4u,"fx-bc FR_MATCHCASE");
_Static_assert(GT_USECRLF == 1u,"fx-bc GT_USECRLF");
_Static_assert(GT_SELECTION == 2u,"fx-bc GT_SELECTION");
_Static_assert(GTL_USECRLF == 1u,"fx-bc GTL_USECRLF");
_Static_assert(GTL_PRECISE == 2u,"fx-bc GTL_PRECISE");
_Static_assert(GTL_CLOSE == 4u,"fx-bc GTL_CLOSE");
_Static_assert(GTL_NUMCHARS == 8u,"fx-bc GTL_NUMCHARS");
_Static_assert(GTL_NUMBYTES == 16u,"fx-bc GTL_NUMBYTES");
_Static_assert(ST_KEEPUNDO == 1u,"fx-bc ST_KEEPUNDO");
_Static_assert(ST_SELECTION == 2u,"fx-bc ST_SELECTION");
_Static_assert(EM_CANPASTE == 1074u,"fx-bc EM_CANPASTE");
_Static_assert(EM_DISPLAYBAND == 1075u,"fx-bc EM_DISPLAYBAND");
_Static_assert(EM_EXGETSEL == 1076u,"fx-bc EM_EXGETSEL");
_Static_assert(EM_EXLIMITTEXT == 1077u,"fx-bc EM_EXLIMITTEXT");
_Static_assert(EM_EXLINEFROMCHAR == 1078u,"fx-bc EM_EXLINEFROMCHAR");
_Static_assert(EM_EXSETSEL == 1079u,"fx-bc EM_EXSETSEL");
_Static_assert(EM_FINDTEXT == 1080u,"fx-bc EM_FINDTEXT");
_Static_assert(EM_FORMATRANGE == 1081u,"fx-bc EM_FORMATRANGE");
_Static_assert(EM_GETCHARFORMAT == 1082u,"fx-bc EM_GETCHARFORMAT");
_Static_assert(EM_GETEVENTMASK == 1083u,"fx-bc EM_GETEVENTMASK");
_Static_assert(EM_GETOLEINTERFACE == 1084u,"fx-bc EM_GETOLEINTERFACE");
_Static_assert(EM_GETPARAFORMAT == 1085u,"fx-bc EM_GETPARAFORMAT");
_Static_assert(EM_GETSELTEXT == 1086u,"fx-bc EM_GETSELTEXT");
_Static_assert(EM_HIDESELECTION == 1087u,"fx-bc EM_HIDESELECTION");
_Static_assert(EM_PASTESPECIAL == 1088u,"fx-bc EM_PASTESPECIAL");
_Static_assert(EM_REQUESTRESIZE == 1089u,"fx-bc EM_REQUESTRESIZE");
_Static_assert(EM_SELECTIONTYPE == 1090u,"fx-bc EM_SELECTIONTYPE");
_Static_assert(EM_SETBKGNDCOLOR == 1091u,"fx-bc EM_SETBKGNDCOLOR");
_Static_assert(EM_SETCHARFORMAT == 1092u,"fx-bc EM_SETCHARFORMAT");
_Static_assert(EM_SETEVENTMASK == 1093u,"fx-bc EM_SETEVENTMASK");
_Static_assert(EM_SETOLECALLBACK == 1094u,"fx-bc EM_SETOLECALLBACK");
_Static_assert(EM_SETPARAFORMAT == 1095u,"fx-bc EM_SETPARAFORMAT");
_Static_assert(EM_SETTARGETDEVICE == 1096u,"fx-bc EM_SETTARGETDEVICE");
_Static_assert(EM_STREAMIN == 1097u,"fx-bc EM_STREAMIN");
_Static_assert(EM_STREAMOUT == 1098u,"fx-bc EM_STREAMOUT");
_Static_assert(EM_GETTEXTRANGE == 1099u,"fx-bc EM_GETTEXTRANGE");
_Static_assert(EM_FINDWORDBREAK == 1100u,"fx-bc EM_FINDWORDBREAK");
_Static_assert(EM_SETOPTIONS == 1101u,"fx-bc EM_SETOPTIONS");
_Static_assert(EM_GETOPTIONS == 1102u,"fx-bc EM_GETOPTIONS");
_Static_assert(EM_FINDTEXTEX == 1103u,"fx-bc EM_FINDTEXTEX");
_Static_assert(EM_GETWORDBREAKPROCEX == 1104u,"fx-bc EM_GETWORDBREAKPROCEX");
_Static_assert(EM_SETWORDBREAKPROCEX == 1105u,"fx-bc EM_SETWORDBREAKPROCEX");
_Static_assert(EM_SETUNDOLIMIT == 1106u,"fx-bc EM_SETUNDOLIMIT");
_Static_assert(EM_REDO == 1108u,"fx-bc EM_REDO");
_Static_assert(EM_CANREDO == 1109u,"fx-bc EM_CANREDO");
_Static_assert(EM_GETUNDONAME == 1110u,"fx-bc EM_GETUNDONAME");
_Static_assert(EM_GETREDONAME == 1111u,"fx-bc EM_GETREDONAME");
_Static_assert(EM_STOPGROUPTYPING == 1112u,"fx-bc EM_STOPGROUPTYPING");
_Static_assert(EM_SETTEXTMODE == 1113u,"fx-bc EM_SETTEXTMODE");
_Static_assert(EM_GETTEXTMODE == 1114u,"fx-bc EM_GETTEXTMODE");
_Static_assert(EM_AUTOURLDETECT == 1115u,"fx-bc EM_AUTOURLDETECT");
_Static_assert(EM_GETAUTOURLDETECT == 1116u,"fx-bc EM_GETAUTOURLDETECT");
_Static_assert(EM_GETTEXTEX == 1118u,"fx-bc EM_GETTEXTEX");
_Static_assert(EM_GETTEXTLENGTHEX == 1119u,"fx-bc EM_GETTEXTLENGTHEX");
_Static_assert(EM_SETTEXTEX == 1121u,"fx-bc EM_SETTEXTEX");
_Static_assert(EM_FINDTEXTW == 1147u,"fx-bc EM_FINDTEXTW");
_Static_assert(EM_FINDTEXTEXW == 1148u,"fx-bc EM_FINDTEXTEXW");
_Static_assert(TM_PLAINTEXT == 1u,"fx-bc TM_PLAINTEXT");
_Static_assert(TM_RICHTEXT == 2u,"fx-bc TM_RICHTEXT");
_Static_assert(TM_SINGLELEVELUNDO == 4u,"fx-bc TM_SINGLELEVELUNDO");
_Static_assert(TM_MULTILEVELUNDO == 8u,"fx-bc TM_MULTILEVELUNDO");
_Static_assert(TM_SINGLECODEPAGE == 16u,"fx-bc TM_SINGLECODEPAGE");
_Static_assert(TM_MULTICODEPAGE == 32u,"fx-bc TM_MULTICODEPAGE");
_Static_assert(PSP_DEFAULT == 0u,"fx-bc PSP_DEFAULT");
_Static_assert(PSP_DLGINDIRECT == 1u,"fx-bc PSP_DLGINDIRECT");
_Static_assert(PSP_USEHICON == 2u,"fx-bc PSP_USEHICON");
_Static_assert(PSP_USEICONID == 4u,"fx-bc PSP_USEICONID");
_Static_assert(PSP_USETITLE == 8u,"fx-bc PSP_USETITLE");
_Static_assert(PSP_RTLREADING == 16u,"fx-bc PSP_RTLREADING");
_Static_assert(PSP_HASHELP == 32u,"fx-bc PSP_HASHELP");
_Static_assert(PSP_USEREFPARENT == 64u,"fx-bc PSP_USEREFPARENT");
_Static_assert(PSP_USECALLBACK == 128u,"fx-bc PSP_USECALLBACK");
_Static_assert(PSP_PREMATURE == 1024u,"fx-bc PSP_PREMATURE");
_Static_assert(PSP_HIDEHEADER == 2048u,"fx-bc PSP_HIDEHEADER");
_Static_assert(PSP_USEHEADERTITLE == 4096u,"fx-bc PSP_USEHEADERTITLE");
_Static_assert(PSP_USEHEADERSUBTITLE == 8192u,"fx-bc PSP_USEHEADERSUBTITLE");
_Static_assert(PSPCB_ADDREF == 0u,"fx-bc PSPCB_ADDREF");
_Static_assert(PSPCB_RELEASE == 1u,"fx-bc PSPCB_RELEASE");
_Static_assert(PSPCB_CREATE == 2u,"fx-bc PSPCB_CREATE");
_Static_assert(PSH_DEFAULT == 0u,"fx-bc PSH_DEFAULT");
_Static_assert(PSH_PROPTITLE == 1u,"fx-bc PSH_PROPTITLE");
_Static_assert(PSH_USEHICON == 2u,"fx-bc PSH_USEHICON");
_Static_assert(PSH_USEICONID == 4u,"fx-bc PSH_USEICONID");
_Static_assert(PSH_PROPSHEETPAGE == 8u,"fx-bc PSH_PROPSHEETPAGE");
_Static_assert(PSH_WIZARDHASFINISH == 16u,"fx-bc PSH_WIZARDHASFINISH");
_Static_assert(PSH_WIZARD == 32u,"fx-bc PSH_WIZARD");
_Static_assert(PSH_USEPSTARTPAGE == 64u,"fx-bc PSH_USEPSTARTPAGE");
_Static_assert(PSH_NOAPPLYNOW == 128u,"fx-bc PSH_NOAPPLYNOW");
_Static_assert(PSH_USECALLBACK == 256u,"fx-bc PSH_USECALLBACK");
_Static_assert(PSH_HASHELP == 512u,"fx-bc PSH_HASHELP");
_Static_assert(PSH_MODELESS == 1024u,"fx-bc PSH_MODELESS");
_Static_assert(PSH_RTLREADING == 2048u,"fx-bc PSH_RTLREADING");
_Static_assert(PSH_WIZARDCONTEXTHELP == 4096u,"fx-bc PSH_WIZARDCONTEXTHELP");
_Static_assert(PSH_WIZARD97_OLD == 8192u,"fx-bc PSH_WIZARD97_OLD");
_Static_assert(PSH_WATERMARK == 32768u,"fx-bc PSH_WATERMARK");
_Static_assert(PSH_USEHBMWATERMARK == 65536u,"fx-bc PSH_USEHBMWATERMARK");
_Static_assert(PSH_USEHPLWATERMARK == 131072u,"fx-bc PSH_USEHPLWATERMARK");
_Static_assert(PSH_STRETCHWATERMARK == 262144u,"fx-bc PSH_STRETCHWATERMARK");
_Static_assert(PSH_HEADER == 524288u,"fx-bc PSH_HEADER");
_Static_assert(PSH_USEHBMHEADER == 1048576u,"fx-bc PSH_USEHBMHEADER");
_Static_assert(PSH_USEPAGELANG == 2097152u,"fx-bc PSH_USEPAGELANG");
_Static_assert(PSH_WIZARD97 == 16777216u,"fx-bc PSH_WIZARD97");
_Static_assert(PSH_NOCONTEXTHELP == 33554432u,"fx-bc PSH_NOCONTEXTHELP");
_Static_assert(PSCB_INITIALIZED == 1u,"fx-bc PSCB_INITIALIZED");
_Static_assert(PSCB_PRECREATE == 2u,"fx-bc PSCB_PRECREATE");
_Static_assert(PSN_FIRST == 4294967096u,"fx-bc PSN_FIRST");
_Static_assert(PSN_SETACTIVE == 4294967096u,"fx-bc PSN_SETACTIVE");
_Static_assert(PSN_KILLACTIVE == 4294967095u,"fx-bc PSN_KILLACTIVE");
_Static_assert(PSN_APPLY == 4294967094u,"fx-bc PSN_APPLY");
_Static_assert(PSN_RESET == 4294967093u,"fx-bc PSN_RESET");
_Static_assert(PSN_HELP == 4294967091u,"fx-bc PSN_HELP");
_Static_assert(PSN_WIZBACK == 4294967090u,"fx-bc PSN_WIZBACK");
_Static_assert(PSN_WIZNEXT == 4294967089u,"fx-bc PSN_WIZNEXT");
_Static_assert(PSN_WIZFINISH == 4294967088u,"fx-bc PSN_WIZFINISH");
_Static_assert(PSN_QUERYCANCEL == 4294967087u,"fx-bc PSN_QUERYCANCEL");
_Static_assert(PSN_GETOBJECT == 4294967086u,"fx-bc PSN_GETOBJECT");
_Static_assert(PSNRET_NOERROR == 0u,"fx-bc PSNRET_NOERROR");
_Static_assert(PSNRET_INVALID == 1u,"fx-bc PSNRET_INVALID");
_Static_assert(PSNRET_INVALID_NOCHANGEPAGE == 2u,"fx-bc PSNRET_INVALID_NOCHANGEPAGE");
_Static_assert(PSM_SETCURSEL == 1125u,"fx-bc PSM_SETCURSEL");
_Static_assert(PSM_REMOVEPAGE == 1126u,"fx-bc PSM_REMOVEPAGE");
_Static_assert(PSM_ADDPAGE == 1127u,"fx-bc PSM_ADDPAGE");
_Static_assert(PSM_CHANGED == 1128u,"fx-bc PSM_CHANGED");
_Static_assert(PSM_RESTARTWINDOWS == 1129u,"fx-bc PSM_RESTARTWINDOWS");
_Static_assert(PSM_REBOOTSYSTEM == 1130u,"fx-bc PSM_REBOOTSYSTEM");
_Static_assert(PSM_CANCELTOCLOSE == 1131u,"fx-bc PSM_CANCELTOCLOSE");
_Static_assert(PSM_QUERYSIBLINGS == 1132u,"fx-bc PSM_QUERYSIBLINGS");
_Static_assert(PSM_UNCHANGED == 1133u,"fx-bc PSM_UNCHANGED");
_Static_assert(PSM_APPLY == 1134u,"fx-bc PSM_APPLY");
_Static_assert(PSM_SETTITLEA == 1135u,"fx-bc PSM_SETTITLEA");
_Static_assert(PSM_SETWIZBUTTONS == 1136u,"fx-bc PSM_SETWIZBUTTONS");
_Static_assert(PSM_PRESSBUTTON == 1137u,"fx-bc PSM_PRESSBUTTON");
_Static_assert(PSM_SETCURSELID == 1138u,"fx-bc PSM_SETCURSELID");
_Static_assert(PSM_SETFINISHTEXTA == 1139u,"fx-bc PSM_SETFINISHTEXTA");
_Static_assert(PSM_GETTABCONTROL == 1140u,"fx-bc PSM_GETTABCONTROL");
_Static_assert(PSM_ISDIALOGMESSAGE == 1141u,"fx-bc PSM_ISDIALOGMESSAGE");
_Static_assert(PSM_GETCURRENTPAGEHWND == 1142u,"fx-bc PSM_GETCURRENTPAGEHWND");
_Static_assert(PSM_INSERTPAGE == 1143u,"fx-bc PSM_INSERTPAGE");
_Static_assert(PSM_SETTITLEW == 1144u,"fx-bc PSM_SETTITLEW");
_Static_assert(PSM_SETFINISHTEXTW == 1145u,"fx-bc PSM_SETFINISHTEXTW");
_Static_assert(PSM_SETHEADERTITLEA == 1149u,"fx-bc PSM_SETHEADERTITLEA");
_Static_assert(PSM_SETHEADERTITLEW == 1150u,"fx-bc PSM_SETHEADERTITLEW");
_Static_assert(PSM_SETHEADERSUBTITLEA == 1151u,"fx-bc PSM_SETHEADERSUBTITLEA");
_Static_assert(PSM_SETHEADERSUBTITLEW == 1152u,"fx-bc PSM_SETHEADERSUBTITLEW");
_Static_assert(PSM_HWNDTOINDEX == 1153u,"fx-bc PSM_HWNDTOINDEX");
_Static_assert(PSM_INDEXTOHWND == 1154u,"fx-bc PSM_INDEXTOHWND");
_Static_assert(PSM_PAGETOINDEX == 1155u,"fx-bc PSM_PAGETOINDEX");
_Static_assert(PSM_INDEXTOPAGE == 1156u,"fx-bc PSM_INDEXTOPAGE");
_Static_assert(PSM_IDTOINDEX == 1157u,"fx-bc PSM_IDTOINDEX");
_Static_assert(PSM_INDEXTOID == 1158u,"fx-bc PSM_INDEXTOID");
_Static_assert(PSM_GETRESULT == 1159u,"fx-bc PSM_GETRESULT");
_Static_assert(PSM_RECALCPAGESIZES == 1160u,"fx-bc PSM_RECALCPAGESIZES");
_Static_assert(PSWIZB_BACK == 1u,"fx-bc PSWIZB_BACK");
_Static_assert(PSWIZB_NEXT == 2u,"fx-bc PSWIZB_NEXT");
_Static_assert(PSWIZB_FINISH == 4u,"fx-bc PSWIZB_FINISH");
_Static_assert(PSWIZB_DISABLEDFINISH == 8u,"fx-bc PSWIZB_DISABLEDFINISH");
_Static_assert(PSBTN_BACK == 0u,"fx-bc PSBTN_BACK");
_Static_assert(PSBTN_NEXT == 1u,"fx-bc PSBTN_NEXT");
_Static_assert(PSBTN_FINISH == 2u,"fx-bc PSBTN_FINISH");
_Static_assert(PSBTN_OK == 3u,"fx-bc PSBTN_OK");
_Static_assert(PSBTN_APPLYNOW == 4u,"fx-bc PSBTN_APPLYNOW");
_Static_assert(PSBTN_CANCEL == 5u,"fx-bc PSBTN_CANCEL");
_Static_assert(PSBTN_HELP == 6u,"fx-bc PSBTN_HELP");
_Static_assert(ID_WIZBACK == 12323u,"fx-bc ID_WIZBACK");
_Static_assert(ID_WIZNEXT == 12324u,"fx-bc ID_WIZNEXT");
_Static_assert(ID_WIZFINISH == 12325u,"fx-bc ID_WIZFINISH");
_Static_assert(ID_APPLY_NOW == 12321u,"fx-bc ID_APPLY_NOW");
_Static_assert(ID_HELP == 9u,"fx-bc ID_HELP");
#if defined(__i386__)
_Static_assert(sizeof(CHARRANGE) == 8,"fx-bc sizeof.CHARRANGE");
_Static_assert(_Alignof(CHARRANGE) == 4,"fx-bc alignof.CHARRANGE");
_Static_assert(__builtin_offsetof(CHARRANGE,cpMin) == 0,"fx-bc offsetof.CHARRANGE.cpMin");
_Static_assert(__builtin_offsetof(CHARRANGE,cpMax) == 4,"fx-bc offsetof.CHARRANGE.cpMax");
_Static_assert(sizeof(EDITSTREAM) == 12,"fx-bc sizeof.EDITSTREAM");
_Static_assert(_Alignof(EDITSTREAM) == 4,"fx-bc alignof.EDITSTREAM");
_Static_assert(__builtin_offsetof(EDITSTREAM,dwCookie) == 0,"fx-bc offsetof.EDITSTREAM.dwCookie");
_Static_assert(__builtin_offsetof(EDITSTREAM,dwError) == 4,"fx-bc offsetof.EDITSTREAM.dwError");
_Static_assert(__builtin_offsetof(EDITSTREAM,pfnCallback) == 8,"fx-bc offsetof.EDITSTREAM.pfnCallback");
_Static_assert(sizeof(CHARFORMATA) == 60,"fx-bc sizeof.CHARFORMATA");
_Static_assert(_Alignof(CHARFORMATA) == 4,"fx-bc alignof.CHARFORMATA");
_Static_assert(__builtin_offsetof(CHARFORMATA,cbSize) == 0,"fx-bc offsetof.CHARFORMATA.cbSize");
_Static_assert(__builtin_offsetof(CHARFORMATA,dwMask) == 4,"fx-bc offsetof.CHARFORMATA.dwMask");
_Static_assert(__builtin_offsetof(CHARFORMATA,dwEffects) == 8,"fx-bc offsetof.CHARFORMATA.dwEffects");
_Static_assert(__builtin_offsetof(CHARFORMATA,yHeight) == 12,"fx-bc offsetof.CHARFORMATA.yHeight");
_Static_assert(__builtin_offsetof(CHARFORMATA,yOffset) == 16,"fx-bc offsetof.CHARFORMATA.yOffset");
_Static_assert(__builtin_offsetof(CHARFORMATA,crTextColor) == 20,"fx-bc offsetof.CHARFORMATA.crTextColor");
_Static_assert(__builtin_offsetof(CHARFORMATA,bCharSet) == 24,"fx-bc offsetof.CHARFORMATA.bCharSet");
_Static_assert(__builtin_offsetof(CHARFORMATA,bPitchAndFamily) == 25,"fx-bc offsetof.CHARFORMATA.bPitchAndFamily");
_Static_assert(__builtin_offsetof(CHARFORMATA,szFaceName) == 26,"fx-bc offsetof.CHARFORMATA.szFaceName");
_Static_assert(sizeof(CHARFORMATW) == 92,"fx-bc sizeof.CHARFORMATW");
_Static_assert(_Alignof(CHARFORMATW) == 4,"fx-bc alignof.CHARFORMATW");
_Static_assert(__builtin_offsetof(CHARFORMATW,cbSize) == 0,"fx-bc offsetof.CHARFORMATW.cbSize");
_Static_assert(__builtin_offsetof(CHARFORMATW,dwMask) == 4,"fx-bc offsetof.CHARFORMATW.dwMask");
_Static_assert(__builtin_offsetof(CHARFORMATW,dwEffects) == 8,"fx-bc offsetof.CHARFORMATW.dwEffects");
_Static_assert(__builtin_offsetof(CHARFORMATW,yHeight) == 12,"fx-bc offsetof.CHARFORMATW.yHeight");
_Static_assert(__builtin_offsetof(CHARFORMATW,yOffset) == 16,"fx-bc offsetof.CHARFORMATW.yOffset");
_Static_assert(__builtin_offsetof(CHARFORMATW,crTextColor) == 20,"fx-bc offsetof.CHARFORMATW.crTextColor");
_Static_assert(__builtin_offsetof(CHARFORMATW,bCharSet) == 24,"fx-bc offsetof.CHARFORMATW.bCharSet");
_Static_assert(__builtin_offsetof(CHARFORMATW,bPitchAndFamily) == 25,"fx-bc offsetof.CHARFORMATW.bPitchAndFamily");
_Static_assert(__builtin_offsetof(CHARFORMATW,szFaceName) == 26,"fx-bc offsetof.CHARFORMATW.szFaceName");
_Static_assert(sizeof(CHARFORMAT2A) == 84,"fx-bc sizeof.CHARFORMAT2A");
_Static_assert(_Alignof(CHARFORMAT2A) == 4,"fx-bc alignof.CHARFORMAT2A");
_Static_assert(__builtin_offsetof(CHARFORMAT2A,cbSize) == 0,"fx-bc offsetof.CHARFORMAT2A.cbSize");
_Static_assert(__builtin_offsetof(CHARFORMAT2A,dwMask) == 4,"fx-bc offsetof.CHARFORMAT2A.dwMask");
_Static_assert(__builtin_offsetof(CHARFORMAT2A,dwEffects) == 8,"fx-bc offsetof.CHARFORMAT2A.dwEffects");
_Static_assert(__builtin_offsetof(CHARFORMAT2A,yHeight) == 12,"fx-bc offsetof.CHARFORMAT2A.yHeight");
_Static_assert(__builtin_offsetof(CHARFORMAT2A,yOffset) == 16,"fx-bc offsetof.CHARFORMAT2A.yOffset");
_Static_assert(__builtin_offsetof(CHARFORMAT2A,crTextColor) == 20,"fx-bc offsetof.CHARFORMAT2A.crTextColor");
_Static_assert(__builtin_offsetof(CHARFORMAT2A,bCharSet) == 24,"fx-bc offsetof.CHARFORMAT2A.bCharSet");
_Static_assert(__builtin_offsetof(CHARFORMAT2A,bPitchAndFamily) == 25,"fx-bc offsetof.CHARFORMAT2A.bPitchAndFamily");
_Static_assert(__builtin_offsetof(CHARFORMAT2A,szFaceName) == 26,"fx-bc offsetof.CHARFORMAT2A.szFaceName");
_Static_assert(__builtin_offsetof(CHARFORMAT2A,pad) == 58,"fx-bc offsetof.CHARFORMAT2A.pad");
_Static_assert(__builtin_offsetof(CHARFORMAT2A,wWeight) == 60,"fx-bc offsetof.CHARFORMAT2A.wWeight");
_Static_assert(__builtin_offsetof(CHARFORMAT2A,sSpacing) == 62,"fx-bc offsetof.CHARFORMAT2A.sSpacing");
_Static_assert(__builtin_offsetof(CHARFORMAT2A,crBackColor) == 64,"fx-bc offsetof.CHARFORMAT2A.crBackColor");
_Static_assert(__builtin_offsetof(CHARFORMAT2A,lcid) == 68,"fx-bc offsetof.CHARFORMAT2A.lcid");
_Static_assert(__builtin_offsetof(CHARFORMAT2A,dwReserved) == 72,"fx-bc offsetof.CHARFORMAT2A.dwReserved");
_Static_assert(__builtin_offsetof(CHARFORMAT2A,sStyle) == 76,"fx-bc offsetof.CHARFORMAT2A.sStyle");
_Static_assert(__builtin_offsetof(CHARFORMAT2A,wKerning) == 78,"fx-bc offsetof.CHARFORMAT2A.wKerning");
_Static_assert(__builtin_offsetof(CHARFORMAT2A,bUnderlineType) == 80,"fx-bc offsetof.CHARFORMAT2A.bUnderlineType");
_Static_assert(__builtin_offsetof(CHARFORMAT2A,bAnimation) == 81,"fx-bc offsetof.CHARFORMAT2A.bAnimation");
_Static_assert(__builtin_offsetof(CHARFORMAT2A,bRevAuthor) == 82,"fx-bc offsetof.CHARFORMAT2A.bRevAuthor");
_Static_assert(sizeof(CHARFORMAT2W) == 116,"fx-bc sizeof.CHARFORMAT2W");
_Static_assert(_Alignof(CHARFORMAT2W) == 4,"fx-bc alignof.CHARFORMAT2W");
_Static_assert(__builtin_offsetof(CHARFORMAT2W,cbSize) == 0,"fx-bc offsetof.CHARFORMAT2W.cbSize");
_Static_assert(__builtin_offsetof(CHARFORMAT2W,dwMask) == 4,"fx-bc offsetof.CHARFORMAT2W.dwMask");
_Static_assert(__builtin_offsetof(CHARFORMAT2W,dwEffects) == 8,"fx-bc offsetof.CHARFORMAT2W.dwEffects");
_Static_assert(__builtin_offsetof(CHARFORMAT2W,yHeight) == 12,"fx-bc offsetof.CHARFORMAT2W.yHeight");
_Static_assert(__builtin_offsetof(CHARFORMAT2W,yOffset) == 16,"fx-bc offsetof.CHARFORMAT2W.yOffset");
_Static_assert(__builtin_offsetof(CHARFORMAT2W,crTextColor) == 20,"fx-bc offsetof.CHARFORMAT2W.crTextColor");
_Static_assert(__builtin_offsetof(CHARFORMAT2W,bCharSet) == 24,"fx-bc offsetof.CHARFORMAT2W.bCharSet");
_Static_assert(__builtin_offsetof(CHARFORMAT2W,bPitchAndFamily) == 25,"fx-bc offsetof.CHARFORMAT2W.bPitchAndFamily");
_Static_assert(__builtin_offsetof(CHARFORMAT2W,szFaceName) == 26,"fx-bc offsetof.CHARFORMAT2W.szFaceName");
_Static_assert(__builtin_offsetof(CHARFORMAT2W,pad) == 90,"fx-bc offsetof.CHARFORMAT2W.pad");
_Static_assert(__builtin_offsetof(CHARFORMAT2W,wWeight) == 92,"fx-bc offsetof.CHARFORMAT2W.wWeight");
_Static_assert(__builtin_offsetof(CHARFORMAT2W,sSpacing) == 94,"fx-bc offsetof.CHARFORMAT2W.sSpacing");
_Static_assert(__builtin_offsetof(CHARFORMAT2W,crBackColor) == 96,"fx-bc offsetof.CHARFORMAT2W.crBackColor");
_Static_assert(__builtin_offsetof(CHARFORMAT2W,lcid) == 100,"fx-bc offsetof.CHARFORMAT2W.lcid");
_Static_assert(__builtin_offsetof(CHARFORMAT2W,dwReserved) == 104,"fx-bc offsetof.CHARFORMAT2W.dwReserved");
_Static_assert(__builtin_offsetof(CHARFORMAT2W,sStyle) == 108,"fx-bc offsetof.CHARFORMAT2W.sStyle");
_Static_assert(__builtin_offsetof(CHARFORMAT2W,wKerning) == 110,"fx-bc offsetof.CHARFORMAT2W.wKerning");
_Static_assert(__builtin_offsetof(CHARFORMAT2W,bUnderlineType) == 112,"fx-bc offsetof.CHARFORMAT2W.bUnderlineType");
_Static_assert(__builtin_offsetof(CHARFORMAT2W,bAnimation) == 113,"fx-bc offsetof.CHARFORMAT2W.bAnimation");
_Static_assert(__builtin_offsetof(CHARFORMAT2W,bRevAuthor) == 114,"fx-bc offsetof.CHARFORMAT2W.bRevAuthor");
_Static_assert(sizeof(PARAFORMAT) == 156,"fx-bc sizeof.PARAFORMAT");
_Static_assert(_Alignof(PARAFORMAT) == 4,"fx-bc alignof.PARAFORMAT");
_Static_assert(__builtin_offsetof(PARAFORMAT,cbSize) == 0,"fx-bc offsetof.PARAFORMAT.cbSize");
_Static_assert(__builtin_offsetof(PARAFORMAT,dwMask) == 4,"fx-bc offsetof.PARAFORMAT.dwMask");
_Static_assert(__builtin_offsetof(PARAFORMAT,wNumbering) == 8,"fx-bc offsetof.PARAFORMAT.wNumbering");
_Static_assert(__builtin_offsetof(PARAFORMAT,wReserved) == 10,"fx-bc offsetof.PARAFORMAT.wReserved");
_Static_assert(__builtin_offsetof(PARAFORMAT,dxStartIndent) == 12,"fx-bc offsetof.PARAFORMAT.dxStartIndent");
_Static_assert(__builtin_offsetof(PARAFORMAT,dxRightIndent) == 16,"fx-bc offsetof.PARAFORMAT.dxRightIndent");
_Static_assert(__builtin_offsetof(PARAFORMAT,dxOffset) == 20,"fx-bc offsetof.PARAFORMAT.dxOffset");
_Static_assert(__builtin_offsetof(PARAFORMAT,wAlignment) == 24,"fx-bc offsetof.PARAFORMAT.wAlignment");
_Static_assert(__builtin_offsetof(PARAFORMAT,cTabCount) == 26,"fx-bc offsetof.PARAFORMAT.cTabCount");
_Static_assert(__builtin_offsetof(PARAFORMAT,rgxTabs) == 28,"fx-bc offsetof.PARAFORMAT.rgxTabs");
_Static_assert(sizeof(PARAFORMAT2) == 188,"fx-bc sizeof.PARAFORMAT2");
_Static_assert(_Alignof(PARAFORMAT2) == 4,"fx-bc alignof.PARAFORMAT2");
_Static_assert(__builtin_offsetof(PARAFORMAT2,cbSize) == 0,"fx-bc offsetof.PARAFORMAT2.cbSize");
_Static_assert(__builtin_offsetof(PARAFORMAT2,dwMask) == 4,"fx-bc offsetof.PARAFORMAT2.dwMask");
_Static_assert(__builtin_offsetof(PARAFORMAT2,wNumbering) == 8,"fx-bc offsetof.PARAFORMAT2.wNumbering");
_Static_assert(__builtin_offsetof(PARAFORMAT2,wEffects) == 10,"fx-bc offsetof.PARAFORMAT2.wEffects");
_Static_assert(__builtin_offsetof(PARAFORMAT2,dxStartIndent) == 12,"fx-bc offsetof.PARAFORMAT2.dxStartIndent");
_Static_assert(__builtin_offsetof(PARAFORMAT2,dxRightIndent) == 16,"fx-bc offsetof.PARAFORMAT2.dxRightIndent");
_Static_assert(__builtin_offsetof(PARAFORMAT2,dxOffset) == 20,"fx-bc offsetof.PARAFORMAT2.dxOffset");
_Static_assert(__builtin_offsetof(PARAFORMAT2,wAlignment) == 24,"fx-bc offsetof.PARAFORMAT2.wAlignment");
_Static_assert(__builtin_offsetof(PARAFORMAT2,cTabCount) == 26,"fx-bc offsetof.PARAFORMAT2.cTabCount");
_Static_assert(__builtin_offsetof(PARAFORMAT2,rgxTabs) == 28,"fx-bc offsetof.PARAFORMAT2.rgxTabs");
_Static_assert(__builtin_offsetof(PARAFORMAT2,dySpaceBefore) == 156,"fx-bc offsetof.PARAFORMAT2.dySpaceBefore");
_Static_assert(__builtin_offsetof(PARAFORMAT2,dySpaceAfter) == 160,"fx-bc offsetof.PARAFORMAT2.dySpaceAfter");
_Static_assert(__builtin_offsetof(PARAFORMAT2,dyLineSpacing) == 164,"fx-bc offsetof.PARAFORMAT2.dyLineSpacing");
_Static_assert(__builtin_offsetof(PARAFORMAT2,sStyle) == 168,"fx-bc offsetof.PARAFORMAT2.sStyle");
_Static_assert(__builtin_offsetof(PARAFORMAT2,bLineSpacingRule) == 170,"fx-bc offsetof.PARAFORMAT2.bLineSpacingRule");
_Static_assert(__builtin_offsetof(PARAFORMAT2,bOutlineLevel) == 171,"fx-bc offsetof.PARAFORMAT2.bOutlineLevel");
_Static_assert(__builtin_offsetof(PARAFORMAT2,wShadingWeight) == 172,"fx-bc offsetof.PARAFORMAT2.wShadingWeight");
_Static_assert(__builtin_offsetof(PARAFORMAT2,wShadingStyle) == 174,"fx-bc offsetof.PARAFORMAT2.wShadingStyle");
_Static_assert(__builtin_offsetof(PARAFORMAT2,wNumberingStart) == 176,"fx-bc offsetof.PARAFORMAT2.wNumberingStart");
_Static_assert(__builtin_offsetof(PARAFORMAT2,wNumberingStyle) == 178,"fx-bc offsetof.PARAFORMAT2.wNumberingStyle");
_Static_assert(__builtin_offsetof(PARAFORMAT2,wNumberingTab) == 180,"fx-bc offsetof.PARAFORMAT2.wNumberingTab");
_Static_assert(__builtin_offsetof(PARAFORMAT2,wBorderSpace) == 182,"fx-bc offsetof.PARAFORMAT2.wBorderSpace");
_Static_assert(__builtin_offsetof(PARAFORMAT2,wBorderWidth) == 184,"fx-bc offsetof.PARAFORMAT2.wBorderWidth");
_Static_assert(__builtin_offsetof(PARAFORMAT2,wBorders) == 186,"fx-bc offsetof.PARAFORMAT2.wBorders");
_Static_assert(sizeof(SELCHANGE) == 24,"fx-bc sizeof.SELCHANGE");
_Static_assert(_Alignof(SELCHANGE) == 4,"fx-bc alignof.SELCHANGE");
_Static_assert(__builtin_offsetof(SELCHANGE,nmhdr) == 0,"fx-bc offsetof.SELCHANGE.nmhdr");
_Static_assert(__builtin_offsetof(SELCHANGE,chrg) == 12,"fx-bc offsetof.SELCHANGE.chrg");
_Static_assert(__builtin_offsetof(SELCHANGE,seltyp) == 20,"fx-bc offsetof.SELCHANGE.seltyp");
_Static_assert(sizeof(TEXTRANGEA) == 12,"fx-bc sizeof.TEXTRANGEA");
_Static_assert(_Alignof(TEXTRANGEA) == 4,"fx-bc alignof.TEXTRANGEA");
_Static_assert(__builtin_offsetof(TEXTRANGEA,chrg) == 0,"fx-bc offsetof.TEXTRANGEA.chrg");
_Static_assert(__builtin_offsetof(TEXTRANGEA,lpstrText) == 8,"fx-bc offsetof.TEXTRANGEA.lpstrText");
_Static_assert(sizeof(TEXTRANGEW) == 12,"fx-bc sizeof.TEXTRANGEW");
_Static_assert(_Alignof(TEXTRANGEW) == 4,"fx-bc alignof.TEXTRANGEW");
_Static_assert(__builtin_offsetof(TEXTRANGEW,chrg) == 0,"fx-bc offsetof.TEXTRANGEW.chrg");
_Static_assert(__builtin_offsetof(TEXTRANGEW,lpstrText) == 8,"fx-bc offsetof.TEXTRANGEW.lpstrText");
_Static_assert(sizeof(FINDTEXTEXA) == 20,"fx-bc sizeof.FINDTEXTEXA");
_Static_assert(_Alignof(FINDTEXTEXA) == 4,"fx-bc alignof.FINDTEXTEXA");
_Static_assert(__builtin_offsetof(FINDTEXTEXA,chrg) == 0,"fx-bc offsetof.FINDTEXTEXA.chrg");
_Static_assert(__builtin_offsetof(FINDTEXTEXA,lpstrText) == 8,"fx-bc offsetof.FINDTEXTEXA.lpstrText");
_Static_assert(__builtin_offsetof(FINDTEXTEXA,chrgText) == 12,"fx-bc offsetof.FINDTEXTEXA.chrgText");
_Static_assert(sizeof(FINDTEXTEXW) == 20,"fx-bc sizeof.FINDTEXTEXW");
_Static_assert(_Alignof(FINDTEXTEXW) == 4,"fx-bc alignof.FINDTEXTEXW");
_Static_assert(__builtin_offsetof(FINDTEXTEXW,chrg) == 0,"fx-bc offsetof.FINDTEXTEXW.chrg");
_Static_assert(__builtin_offsetof(FINDTEXTEXW,lpstrText) == 8,"fx-bc offsetof.FINDTEXTEXW.lpstrText");
_Static_assert(__builtin_offsetof(FINDTEXTEXW,chrgText) == 12,"fx-bc offsetof.FINDTEXTEXW.chrgText");
_Static_assert(sizeof(GETTEXTEX) == 20,"fx-bc sizeof.GETTEXTEX");
_Static_assert(_Alignof(GETTEXTEX) == 4,"fx-bc alignof.GETTEXTEX");
_Static_assert(__builtin_offsetof(GETTEXTEX,cb) == 0,"fx-bc offsetof.GETTEXTEX.cb");
_Static_assert(__builtin_offsetof(GETTEXTEX,flags) == 4,"fx-bc offsetof.GETTEXTEX.flags");
_Static_assert(__builtin_offsetof(GETTEXTEX,codepage) == 8,"fx-bc offsetof.GETTEXTEX.codepage");
_Static_assert(__builtin_offsetof(GETTEXTEX,lpDefaultChar) == 12,"fx-bc offsetof.GETTEXTEX.lpDefaultChar");
_Static_assert(__builtin_offsetof(GETTEXTEX,lpUsedDefChar) == 16,"fx-bc offsetof.GETTEXTEX.lpUsedDefChar");
_Static_assert(sizeof(GETTEXTLENGTHEX) == 8,"fx-bc sizeof.GETTEXTLENGTHEX");
_Static_assert(_Alignof(GETTEXTLENGTHEX) == 4,"fx-bc alignof.GETTEXTLENGTHEX");
_Static_assert(__builtin_offsetof(GETTEXTLENGTHEX,flags) == 0,"fx-bc offsetof.GETTEXTLENGTHEX.flags");
_Static_assert(__builtin_offsetof(GETTEXTLENGTHEX,codepage) == 4,"fx-bc offsetof.GETTEXTLENGTHEX.codepage");
_Static_assert(sizeof(SETTEXTEX) == 8,"fx-bc sizeof.SETTEXTEX");
_Static_assert(_Alignof(SETTEXTEX) == 4,"fx-bc alignof.SETTEXTEX");
_Static_assert(__builtin_offsetof(SETTEXTEX,flags) == 0,"fx-bc offsetof.SETTEXTEX.flags");
_Static_assert(__builtin_offsetof(SETTEXTEX,codepage) == 4,"fx-bc offsetof.SETTEXTEX.codepage");
_Static_assert(sizeof(FORMATRANGE) == 48,"fx-bc sizeof.FORMATRANGE");
_Static_assert(_Alignof(FORMATRANGE) == 4,"fx-bc alignof.FORMATRANGE");
_Static_assert(__builtin_offsetof(FORMATRANGE,hdc) == 0,"fx-bc offsetof.FORMATRANGE.hdc");
_Static_assert(__builtin_offsetof(FORMATRANGE,hdcTarget) == 4,"fx-bc offsetof.FORMATRANGE.hdcTarget");
_Static_assert(__builtin_offsetof(FORMATRANGE,rc) == 8,"fx-bc offsetof.FORMATRANGE.rc");
_Static_assert(__builtin_offsetof(FORMATRANGE,rcPage) == 24,"fx-bc offsetof.FORMATRANGE.rcPage");
_Static_assert(__builtin_offsetof(FORMATRANGE,chrg) == 40,"fx-bc offsetof.FORMATRANGE.chrg");
_Static_assert(sizeof(REQRESIZE) == 28,"fx-bc sizeof.REQRESIZE");
_Static_assert(_Alignof(REQRESIZE) == 4,"fx-bc alignof.REQRESIZE");
_Static_assert(__builtin_offsetof(REQRESIZE,nmhdr) == 0,"fx-bc offsetof.REQRESIZE.nmhdr");
_Static_assert(__builtin_offsetof(REQRESIZE,rc) == 12,"fx-bc offsetof.REQRESIZE.rc");
_Static_assert(sizeof(MSGFILTER) == 24,"fx-bc sizeof.MSGFILTER");
_Static_assert(_Alignof(MSGFILTER) == 4,"fx-bc alignof.MSGFILTER");
_Static_assert(__builtin_offsetof(MSGFILTER,nmhdr) == 0,"fx-bc offsetof.MSGFILTER.nmhdr");
_Static_assert(__builtin_offsetof(MSGFILTER,msg) == 12,"fx-bc offsetof.MSGFILTER.msg");
_Static_assert(__builtin_offsetof(MSGFILTER,wParam) == 16,"fx-bc offsetof.MSGFILTER.wParam");
_Static_assert(__builtin_offsetof(MSGFILTER,lParam) == 20,"fx-bc offsetof.MSGFILTER.lParam");
_Static_assert(sizeof(ENPROTECTED) == 32,"fx-bc sizeof.ENPROTECTED");
_Static_assert(_Alignof(ENPROTECTED) == 4,"fx-bc alignof.ENPROTECTED");
_Static_assert(__builtin_offsetof(ENPROTECTED,nmhdr) == 0,"fx-bc offsetof.ENPROTECTED.nmhdr");
_Static_assert(__builtin_offsetof(ENPROTECTED,msg) == 12,"fx-bc offsetof.ENPROTECTED.msg");
_Static_assert(__builtin_offsetof(ENPROTECTED,wParam) == 16,"fx-bc offsetof.ENPROTECTED.wParam");
_Static_assert(__builtin_offsetof(ENPROTECTED,lParam) == 20,"fx-bc offsetof.ENPROTECTED.lParam");
_Static_assert(__builtin_offsetof(ENPROTECTED,chrg) == 24,"fx-bc offsetof.ENPROTECTED.chrg");
_Static_assert(sizeof(ENLINK) == 32,"fx-bc sizeof.ENLINK");
_Static_assert(_Alignof(ENLINK) == 4,"fx-bc alignof.ENLINK");
_Static_assert(__builtin_offsetof(ENLINK,nmhdr) == 0,"fx-bc offsetof.ENLINK.nmhdr");
_Static_assert(__builtin_offsetof(ENLINK,msg) == 12,"fx-bc offsetof.ENLINK.msg");
_Static_assert(__builtin_offsetof(ENLINK,wParam) == 16,"fx-bc offsetof.ENLINK.wParam");
_Static_assert(__builtin_offsetof(ENLINK,lParam) == 20,"fx-bc offsetof.ENLINK.lParam");
_Static_assert(__builtin_offsetof(ENLINK,chrg) == 24,"fx-bc offsetof.ENLINK.chrg");
_Static_assert(sizeof(PROPSHEETPAGEA) == 48,"fx-bc sizeof.PROPSHEETPAGEA");
_Static_assert(_Alignof(PROPSHEETPAGEA) == 4,"fx-bc alignof.PROPSHEETPAGEA");
_Static_assert(__builtin_offsetof(PROPSHEETPAGEA,dwSize) == 0,"fx-bc offsetof.PROPSHEETPAGEA.dwSize");
_Static_assert(__builtin_offsetof(PROPSHEETPAGEA,dwFlags) == 4,"fx-bc offsetof.PROPSHEETPAGEA.dwFlags");
_Static_assert(__builtin_offsetof(PROPSHEETPAGEA,hInstance) == 8,"fx-bc offsetof.PROPSHEETPAGEA.hInstance");
_Static_assert(__builtin_offsetof(PROPSHEETPAGEA,pszTemplate) == 12,"fx-bc offsetof.PROPSHEETPAGEA.pszTemplate");
_Static_assert(__builtin_offsetof(PROPSHEETPAGEA,pResource) == 12,"fx-bc offsetof.PROPSHEETPAGEA.pResource");
_Static_assert(__builtin_offsetof(PROPSHEETPAGEA,hIcon) == 16,"fx-bc offsetof.PROPSHEETPAGEA.hIcon");
_Static_assert(__builtin_offsetof(PROPSHEETPAGEA,pszIcon) == 16,"fx-bc offsetof.PROPSHEETPAGEA.pszIcon");
_Static_assert(__builtin_offsetof(PROPSHEETPAGEA,pszTitle) == 20,"fx-bc offsetof.PROPSHEETPAGEA.pszTitle");
_Static_assert(__builtin_offsetof(PROPSHEETPAGEA,pfnDlgProc) == 24,"fx-bc offsetof.PROPSHEETPAGEA.pfnDlgProc");
_Static_assert(__builtin_offsetof(PROPSHEETPAGEA,lParam) == 28,"fx-bc offsetof.PROPSHEETPAGEA.lParam");
_Static_assert(__builtin_offsetof(PROPSHEETPAGEA,pfnCallback) == 32,"fx-bc offsetof.PROPSHEETPAGEA.pfnCallback");
_Static_assert(__builtin_offsetof(PROPSHEETPAGEA,pcRefParent) == 36,"fx-bc offsetof.PROPSHEETPAGEA.pcRefParent");
_Static_assert(__builtin_offsetof(PROPSHEETPAGEA,pszHeaderTitle) == 40,"fx-bc offsetof.PROPSHEETPAGEA.pszHeaderTitle");
_Static_assert(__builtin_offsetof(PROPSHEETPAGEA,pszHeaderSubTitle) == 44,"fx-bc offsetof.PROPSHEETPAGEA.pszHeaderSubTitle");
_Static_assert(sizeof(PROPSHEETPAGEW) == 48,"fx-bc sizeof.PROPSHEETPAGEW");
_Static_assert(_Alignof(PROPSHEETPAGEW) == 4,"fx-bc alignof.PROPSHEETPAGEW");
_Static_assert(__builtin_offsetof(PROPSHEETPAGEW,dwSize) == 0,"fx-bc offsetof.PROPSHEETPAGEW.dwSize");
_Static_assert(__builtin_offsetof(PROPSHEETPAGEW,dwFlags) == 4,"fx-bc offsetof.PROPSHEETPAGEW.dwFlags");
_Static_assert(__builtin_offsetof(PROPSHEETPAGEW,hInstance) == 8,"fx-bc offsetof.PROPSHEETPAGEW.hInstance");
_Static_assert(__builtin_offsetof(PROPSHEETPAGEW,pszTemplate) == 12,"fx-bc offsetof.PROPSHEETPAGEW.pszTemplate");
_Static_assert(__builtin_offsetof(PROPSHEETPAGEW,pResource) == 12,"fx-bc offsetof.PROPSHEETPAGEW.pResource");
_Static_assert(__builtin_offsetof(PROPSHEETPAGEW,hIcon) == 16,"fx-bc offsetof.PROPSHEETPAGEW.hIcon");
_Static_assert(__builtin_offsetof(PROPSHEETPAGEW,pszIcon) == 16,"fx-bc offsetof.PROPSHEETPAGEW.pszIcon");
_Static_assert(__builtin_offsetof(PROPSHEETPAGEW,pszTitle) == 20,"fx-bc offsetof.PROPSHEETPAGEW.pszTitle");
_Static_assert(__builtin_offsetof(PROPSHEETPAGEW,pfnDlgProc) == 24,"fx-bc offsetof.PROPSHEETPAGEW.pfnDlgProc");
_Static_assert(__builtin_offsetof(PROPSHEETPAGEW,lParam) == 28,"fx-bc offsetof.PROPSHEETPAGEW.lParam");
_Static_assert(__builtin_offsetof(PROPSHEETPAGEW,pfnCallback) == 32,"fx-bc offsetof.PROPSHEETPAGEW.pfnCallback");
_Static_assert(__builtin_offsetof(PROPSHEETPAGEW,pcRefParent) == 36,"fx-bc offsetof.PROPSHEETPAGEW.pcRefParent");
_Static_assert(__builtin_offsetof(PROPSHEETPAGEW,pszHeaderTitle) == 40,"fx-bc offsetof.PROPSHEETPAGEW.pszHeaderTitle");
_Static_assert(__builtin_offsetof(PROPSHEETPAGEW,pszHeaderSubTitle) == 44,"fx-bc offsetof.PROPSHEETPAGEW.pszHeaderSubTitle");
_Static_assert(sizeof(PROPSHEETHEADERA) == 52,"fx-bc sizeof.PROPSHEETHEADERA");
_Static_assert(_Alignof(PROPSHEETHEADERA) == 4,"fx-bc alignof.PROPSHEETHEADERA");
_Static_assert(__builtin_offsetof(PROPSHEETHEADERA,dwSize) == 0,"fx-bc offsetof.PROPSHEETHEADERA.dwSize");
_Static_assert(__builtin_offsetof(PROPSHEETHEADERA,dwFlags) == 4,"fx-bc offsetof.PROPSHEETHEADERA.dwFlags");
_Static_assert(__builtin_offsetof(PROPSHEETHEADERA,hwndParent) == 8,"fx-bc offsetof.PROPSHEETHEADERA.hwndParent");
_Static_assert(__builtin_offsetof(PROPSHEETHEADERA,hInstance) == 12,"fx-bc offsetof.PROPSHEETHEADERA.hInstance");
_Static_assert(__builtin_offsetof(PROPSHEETHEADERA,hIcon) == 16,"fx-bc offsetof.PROPSHEETHEADERA.hIcon");
_Static_assert(__builtin_offsetof(PROPSHEETHEADERA,pszIcon) == 16,"fx-bc offsetof.PROPSHEETHEADERA.pszIcon");
_Static_assert(__builtin_offsetof(PROPSHEETHEADERA,pszCaption) == 20,"fx-bc offsetof.PROPSHEETHEADERA.pszCaption");
_Static_assert(__builtin_offsetof(PROPSHEETHEADERA,nPages) == 24,"fx-bc offsetof.PROPSHEETHEADERA.nPages");
_Static_assert(__builtin_offsetof(PROPSHEETHEADERA,nStartPage) == 28,"fx-bc offsetof.PROPSHEETHEADERA.nStartPage");
_Static_assert(__builtin_offsetof(PROPSHEETHEADERA,pStartPage) == 28,"fx-bc offsetof.PROPSHEETHEADERA.pStartPage");
_Static_assert(__builtin_offsetof(PROPSHEETHEADERA,ppsp) == 32,"fx-bc offsetof.PROPSHEETHEADERA.ppsp");
_Static_assert(__builtin_offsetof(PROPSHEETHEADERA,phpage) == 32,"fx-bc offsetof.PROPSHEETHEADERA.phpage");
_Static_assert(__builtin_offsetof(PROPSHEETHEADERA,pfnCallback) == 36,"fx-bc offsetof.PROPSHEETHEADERA.pfnCallback");
_Static_assert(__builtin_offsetof(PROPSHEETHEADERA,hbmWatermark) == 40,"fx-bc offsetof.PROPSHEETHEADERA.hbmWatermark");
_Static_assert(__builtin_offsetof(PROPSHEETHEADERA,pszbmWatermark) == 40,"fx-bc offsetof.PROPSHEETHEADERA.pszbmWatermark");
_Static_assert(__builtin_offsetof(PROPSHEETHEADERA,hplWatermark) == 44,"fx-bc offsetof.PROPSHEETHEADERA.hplWatermark");
_Static_assert(__builtin_offsetof(PROPSHEETHEADERA,hbmHeader) == 48,"fx-bc offsetof.PROPSHEETHEADERA.hbmHeader");
_Static_assert(__builtin_offsetof(PROPSHEETHEADERA,pszbmHeader) == 48,"fx-bc offsetof.PROPSHEETHEADERA.pszbmHeader");
_Static_assert(sizeof(PROPSHEETHEADERW) == 52,"fx-bc sizeof.PROPSHEETHEADERW");
_Static_assert(_Alignof(PROPSHEETHEADERW) == 4,"fx-bc alignof.PROPSHEETHEADERW");
_Static_assert(__builtin_offsetof(PROPSHEETHEADERW,dwSize) == 0,"fx-bc offsetof.PROPSHEETHEADERW.dwSize");
_Static_assert(__builtin_offsetof(PROPSHEETHEADERW,dwFlags) == 4,"fx-bc offsetof.PROPSHEETHEADERW.dwFlags");
_Static_assert(__builtin_offsetof(PROPSHEETHEADERW,hwndParent) == 8,"fx-bc offsetof.PROPSHEETHEADERW.hwndParent");
_Static_assert(__builtin_offsetof(PROPSHEETHEADERW,hInstance) == 12,"fx-bc offsetof.PROPSHEETHEADERW.hInstance");
_Static_assert(__builtin_offsetof(PROPSHEETHEADERW,hIcon) == 16,"fx-bc offsetof.PROPSHEETHEADERW.hIcon");
_Static_assert(__builtin_offsetof(PROPSHEETHEADERW,pszIcon) == 16,"fx-bc offsetof.PROPSHEETHEADERW.pszIcon");
_Static_assert(__builtin_offsetof(PROPSHEETHEADERW,pszCaption) == 20,"fx-bc offsetof.PROPSHEETHEADERW.pszCaption");
_Static_assert(__builtin_offsetof(PROPSHEETHEADERW,nPages) == 24,"fx-bc offsetof.PROPSHEETHEADERW.nPages");
_Static_assert(__builtin_offsetof(PROPSHEETHEADERW,nStartPage) == 28,"fx-bc offsetof.PROPSHEETHEADERW.nStartPage");
_Static_assert(__builtin_offsetof(PROPSHEETHEADERW,pStartPage) == 28,"fx-bc offsetof.PROPSHEETHEADERW.pStartPage");
_Static_assert(__builtin_offsetof(PROPSHEETHEADERW,ppsp) == 32,"fx-bc offsetof.PROPSHEETHEADERW.ppsp");
_Static_assert(__builtin_offsetof(PROPSHEETHEADERW,phpage) == 32,"fx-bc offsetof.PROPSHEETHEADERW.phpage");
_Static_assert(__builtin_offsetof(PROPSHEETHEADERW,pfnCallback) == 36,"fx-bc offsetof.PROPSHEETHEADERW.pfnCallback");
_Static_assert(__builtin_offsetof(PROPSHEETHEADERW,hbmWatermark) == 40,"fx-bc offsetof.PROPSHEETHEADERW.hbmWatermark");
_Static_assert(__builtin_offsetof(PROPSHEETHEADERW,pszbmWatermark) == 40,"fx-bc offsetof.PROPSHEETHEADERW.pszbmWatermark");
_Static_assert(__builtin_offsetof(PROPSHEETHEADERW,hplWatermark) == 44,"fx-bc offsetof.PROPSHEETHEADERW.hplWatermark");
_Static_assert(__builtin_offsetof(PROPSHEETHEADERW,hbmHeader) == 48,"fx-bc offsetof.PROPSHEETHEADERW.hbmHeader");
_Static_assert(__builtin_offsetof(PROPSHEETHEADERW,pszbmHeader) == 48,"fx-bc offsetof.PROPSHEETHEADERW.pszbmHeader");
_Static_assert(sizeof(PSHNOTIFY) == 16,"fx-bc sizeof.PSHNOTIFY");
_Static_assert(_Alignof(PSHNOTIFY) == 4,"fx-bc alignof.PSHNOTIFY");
_Static_assert(__builtin_offsetof(PSHNOTIFY,hdr) == 0,"fx-bc offsetof.PSHNOTIFY.hdr");
_Static_assert(__builtin_offsetof(PSHNOTIFY,lParam) == 12,"fx-bc offsetof.PSHNOTIFY.lParam");
_Static_assert(sizeof(HPROPSHEETPAGE) == 4,"fx-bc sizeof.HPROPSHEETPAGE");
_Static_assert(_Alignof(HPROPSHEETPAGE) == 4,"fx-bc alignof.HPROPSHEETPAGE");
_Static_assert(sizeof(EDITSTREAMCALLBACK) == 4,"fx-bc sizeof.EDITSTREAMCALLBACK");
_Static_assert(_Alignof(EDITSTREAMCALLBACK) == 4,"fx-bc alignof.EDITSTREAMCALLBACK");
_Static_assert(sizeof(LPFNPSPCALLBACKA) == 4,"fx-bc sizeof.LPFNPSPCALLBACKA");
_Static_assert(_Alignof(LPFNPSPCALLBACKA) == 4,"fx-bc alignof.LPFNPSPCALLBACKA");
_Static_assert(sizeof(LPFNPSPCALLBACKW) == 4,"fx-bc sizeof.LPFNPSPCALLBACKW");
_Static_assert(_Alignof(LPFNPSPCALLBACKW) == 4,"fx-bc alignof.LPFNPSPCALLBACKW");
_Static_assert(sizeof(PFNPROPSHEETCALLBACK) == 4,"fx-bc sizeof.PFNPROPSHEETCALLBACK");
_Static_assert(_Alignof(PFNPROPSHEETCALLBACK) == 4,"fx-bc alignof.PFNPROPSHEETCALLBACK");
_Static_assert(sizeof(((CHARFORMATA *)0)->szFaceName) == 32,"fx-bc ANSI face capacity");
_Static_assert(sizeof(((CHARFORMATW *)0)->szFaceName)/sizeof(WCHAR) == 32,"fx-bc Unicode face capacity");
_Static_assert(sizeof(((PARAFORMAT *)0)->rgxTabs)/sizeof(LONG) == 32,"fx-bc tab capacity");
#endif
_Static_assert(__builtin_types_compatible_p(__typeof__(&CiukiRichEditRegister),BOOL (W32API *)(void)),"fx-bc CiukiRichEditRegister signature");
_Static_assert(__builtin_types_compatible_p(__typeof__(&CreatePropertySheetPageA),HPROPSHEETPAGE (W32API *)(const PROPSHEETPAGEA *)),"fx-bc CreatePropertySheetPageA signature");
_Static_assert(__builtin_types_compatible_p(__typeof__(&CreatePropertySheetPageW),HPROPSHEETPAGE (W32API *)(const PROPSHEETPAGEW *)),"fx-bc CreatePropertySheetPageW signature");
_Static_assert(__builtin_types_compatible_p(__typeof__(&DestroyPropertySheetPage),BOOL (W32API *)(HPROPSHEETPAGE)),"fx-bc DestroyPropertySheetPage signature");
_Static_assert(__builtin_types_compatible_p(__typeof__(&PropertySheetA),intptr_t (W32API *)(const PROPSHEETHEADERA *)),"fx-bc PropertySheetA signature");
_Static_assert(__builtin_types_compatible_p(__typeof__(&PropertySheetW),intptr_t (W32API *)(const PROPSHEETHEADERW *)),"fx-bc PropertySheetW signature");

/* fx-bc-pr round 2: literal Windows 98 spool records. */
_Static_assert(PRINTER_ATTRIBUTE_NETWORK==0x10u,"PRINTER_ATTRIBUTE_NETWORK");
_Static_assert(JOB_CONTROL_RESTART==4u,"JOB_CONTROL_RESTART");
#if defined(__i386__)
_Static_assert(sizeof(DRIVER_INFO_3A)==40,"DRIVER_INFO_3A size");
_Static_assert(_Alignof(DRIVER_INFO_3A)==4,"DRIVER_INFO_3A alignment");
_Static_assert(__builtin_offsetof(DRIVER_INFO_3A,cVersion)==0,"DRIVER_INFO_3A.cVersion");
_Static_assert(__builtin_offsetof(DRIVER_INFO_3A,pName)==4,"DRIVER_INFO_3A.pName");
_Static_assert(__builtin_offsetof(DRIVER_INFO_3A,pEnvironment)==8,"DRIVER_INFO_3A.pEnvironment");
_Static_assert(__builtin_offsetof(DRIVER_INFO_3A,pDriverPath)==12,"DRIVER_INFO_3A.pDriverPath");
_Static_assert(__builtin_offsetof(DRIVER_INFO_3A,pDataFile)==16,"DRIVER_INFO_3A.pDataFile");
_Static_assert(__builtin_offsetof(DRIVER_INFO_3A,pConfigFile)==20,"DRIVER_INFO_3A.pConfigFile");
_Static_assert(__builtin_offsetof(DRIVER_INFO_3A,pHelpFile)==24,"DRIVER_INFO_3A.pHelpFile");
_Static_assert(__builtin_offsetof(DRIVER_INFO_3A,pDependentFiles)==28,"DRIVER_INFO_3A.pDependentFiles");
_Static_assert(__builtin_offsetof(DRIVER_INFO_3A,pMonitorName)==32,"DRIVER_INFO_3A.pMonitorName");
_Static_assert(__builtin_offsetof(DRIVER_INFO_3A,pDefaultDataType)==36,"DRIVER_INFO_3A.pDefaultDataType");
_Static_assert(sizeof(DRIVER_INFO_3W)==40,"DRIVER_INFO_3W size");
_Static_assert(_Alignof(DRIVER_INFO_3W)==4,"DRIVER_INFO_3W alignment");
_Static_assert(__builtin_offsetof(DRIVER_INFO_3W,cVersion)==0,"DRIVER_INFO_3W.cVersion");
_Static_assert(__builtin_offsetof(DRIVER_INFO_3W,pName)==4,"DRIVER_INFO_3W.pName");
_Static_assert(__builtin_offsetof(DRIVER_INFO_3W,pEnvironment)==8,"DRIVER_INFO_3W.pEnvironment");
_Static_assert(__builtin_offsetof(DRIVER_INFO_3W,pDriverPath)==12,"DRIVER_INFO_3W.pDriverPath");
_Static_assert(__builtin_offsetof(DRIVER_INFO_3W,pDataFile)==16,"DRIVER_INFO_3W.pDataFile");
_Static_assert(__builtin_offsetof(DRIVER_INFO_3W,pConfigFile)==20,"DRIVER_INFO_3W.pConfigFile");
_Static_assert(__builtin_offsetof(DRIVER_INFO_3W,pHelpFile)==24,"DRIVER_INFO_3W.pHelpFile");
_Static_assert(__builtin_offsetof(DRIVER_INFO_3W,pDependentFiles)==28,"DRIVER_INFO_3W.pDependentFiles");
_Static_assert(__builtin_offsetof(DRIVER_INFO_3W,pMonitorName)==32,"DRIVER_INFO_3W.pMonitorName");
_Static_assert(__builtin_offsetof(DRIVER_INFO_3W,pDefaultDataType)==36,"DRIVER_INFO_3W.pDefaultDataType");
_Static_assert(sizeof(DRIVER_INFO_5A)==36,"DRIVER_INFO_5A size");
_Static_assert(_Alignof(DRIVER_INFO_5A)==4,"DRIVER_INFO_5A alignment");
_Static_assert(__builtin_offsetof(DRIVER_INFO_5A,cVersion)==0,"DRIVER_INFO_5A.cVersion");
_Static_assert(__builtin_offsetof(DRIVER_INFO_5A,pName)==4,"DRIVER_INFO_5A.pName");
_Static_assert(__builtin_offsetof(DRIVER_INFO_5A,pEnvironment)==8,"DRIVER_INFO_5A.pEnvironment");
_Static_assert(__builtin_offsetof(DRIVER_INFO_5A,pDriverPath)==12,"DRIVER_INFO_5A.pDriverPath");
_Static_assert(__builtin_offsetof(DRIVER_INFO_5A,pDataFile)==16,"DRIVER_INFO_5A.pDataFile");
_Static_assert(__builtin_offsetof(DRIVER_INFO_5A,pConfigFile)==20,"DRIVER_INFO_5A.pConfigFile");
_Static_assert(__builtin_offsetof(DRIVER_INFO_5A,dwDriverAttributes)==24,"DRIVER_INFO_5A.dwDriverAttributes");
_Static_assert(__builtin_offsetof(DRIVER_INFO_5A,dwConfigVersion)==28,"DRIVER_INFO_5A.dwConfigVersion");
_Static_assert(__builtin_offsetof(DRIVER_INFO_5A,dwDriverVersion)==32,"DRIVER_INFO_5A.dwDriverVersion");
_Static_assert(sizeof(DRIVER_INFO_5W)==36,"DRIVER_INFO_5W size");
_Static_assert(_Alignof(DRIVER_INFO_5W)==4,"DRIVER_INFO_5W alignment");
_Static_assert(__builtin_offsetof(DRIVER_INFO_5W,cVersion)==0,"DRIVER_INFO_5W.cVersion");
_Static_assert(__builtin_offsetof(DRIVER_INFO_5W,pName)==4,"DRIVER_INFO_5W.pName");
_Static_assert(__builtin_offsetof(DRIVER_INFO_5W,pEnvironment)==8,"DRIVER_INFO_5W.pEnvironment");
_Static_assert(__builtin_offsetof(DRIVER_INFO_5W,pDriverPath)==12,"DRIVER_INFO_5W.pDriverPath");
_Static_assert(__builtin_offsetof(DRIVER_INFO_5W,pDataFile)==16,"DRIVER_INFO_5W.pDataFile");
_Static_assert(__builtin_offsetof(DRIVER_INFO_5W,pConfigFile)==20,"DRIVER_INFO_5W.pConfigFile");
_Static_assert(__builtin_offsetof(DRIVER_INFO_5W,dwDriverAttributes)==24,"DRIVER_INFO_5W.dwDriverAttributes");
_Static_assert(__builtin_offsetof(DRIVER_INFO_5W,dwConfigVersion)==28,"DRIVER_INFO_5W.dwConfigVersion");
_Static_assert(__builtin_offsetof(DRIVER_INFO_5W,dwDriverVersion)==32,"DRIVER_INFO_5W.dwDriverVersion");
_Static_assert(sizeof(JOB_INFO_2A)==104,"JOB_INFO_2A size");
_Static_assert(_Alignof(JOB_INFO_2A)==4,"JOB_INFO_2A alignment");
_Static_assert(__builtin_offsetof(JOB_INFO_2A,JobId)==0,"JOB_INFO_2A.JobId");
_Static_assert(__builtin_offsetof(JOB_INFO_2A,pPrinterName)==4,"JOB_INFO_2A.pPrinterName");
_Static_assert(__builtin_offsetof(JOB_INFO_2A,pMachineName)==8,"JOB_INFO_2A.pMachineName");
_Static_assert(__builtin_offsetof(JOB_INFO_2A,pUserName)==12,"JOB_INFO_2A.pUserName");
_Static_assert(__builtin_offsetof(JOB_INFO_2A,pDocument)==16,"JOB_INFO_2A.pDocument");
_Static_assert(__builtin_offsetof(JOB_INFO_2A,pNotifyName)==20,"JOB_INFO_2A.pNotifyName");
_Static_assert(__builtin_offsetof(JOB_INFO_2A,pDatatype)==24,"JOB_INFO_2A.pDatatype");
_Static_assert(__builtin_offsetof(JOB_INFO_2A,pPrintProcessor)==28,"JOB_INFO_2A.pPrintProcessor");
_Static_assert(__builtin_offsetof(JOB_INFO_2A,pParameters)==32,"JOB_INFO_2A.pParameters");
_Static_assert(__builtin_offsetof(JOB_INFO_2A,pDriverName)==36,"JOB_INFO_2A.pDriverName");
_Static_assert(__builtin_offsetof(JOB_INFO_2A,pDevMode)==40,"JOB_INFO_2A.pDevMode");
_Static_assert(__builtin_offsetof(JOB_INFO_2A,pStatus)==44,"JOB_INFO_2A.pStatus");
_Static_assert(__builtin_offsetof(JOB_INFO_2A,pSecurityDescriptor)==48,"JOB_INFO_2A.pSecurityDescriptor");
_Static_assert(__builtin_offsetof(JOB_INFO_2A,Status)==52,"JOB_INFO_2A.Status");
_Static_assert(__builtin_offsetof(JOB_INFO_2A,Priority)==56,"JOB_INFO_2A.Priority");
_Static_assert(__builtin_offsetof(JOB_INFO_2A,Position)==60,"JOB_INFO_2A.Position");
_Static_assert(__builtin_offsetof(JOB_INFO_2A,StartTime)==64,"JOB_INFO_2A.StartTime");
_Static_assert(__builtin_offsetof(JOB_INFO_2A,UntilTime)==68,"JOB_INFO_2A.UntilTime");
_Static_assert(__builtin_offsetof(JOB_INFO_2A,TotalPages)==72,"JOB_INFO_2A.TotalPages");
_Static_assert(__builtin_offsetof(JOB_INFO_2A,Size)==76,"JOB_INFO_2A.Size");
_Static_assert(__builtin_offsetof(JOB_INFO_2A,Submitted)==80,"JOB_INFO_2A.Submitted");
_Static_assert(__builtin_offsetof(JOB_INFO_2A,Time)==96,"JOB_INFO_2A.Time");
_Static_assert(__builtin_offsetof(JOB_INFO_2A,PagesPrinted)==100,"JOB_INFO_2A.PagesPrinted");
_Static_assert(sizeof(JOB_INFO_2W)==104,"JOB_INFO_2W size");
_Static_assert(_Alignof(JOB_INFO_2W)==4,"JOB_INFO_2W alignment");
_Static_assert(__builtin_offsetof(JOB_INFO_2W,JobId)==0,"JOB_INFO_2W.JobId");
_Static_assert(__builtin_offsetof(JOB_INFO_2W,pPrinterName)==4,"JOB_INFO_2W.pPrinterName");
_Static_assert(__builtin_offsetof(JOB_INFO_2W,pMachineName)==8,"JOB_INFO_2W.pMachineName");
_Static_assert(__builtin_offsetof(JOB_INFO_2W,pUserName)==12,"JOB_INFO_2W.pUserName");
_Static_assert(__builtin_offsetof(JOB_INFO_2W,pDocument)==16,"JOB_INFO_2W.pDocument");
_Static_assert(__builtin_offsetof(JOB_INFO_2W,pNotifyName)==20,"JOB_INFO_2W.pNotifyName");
_Static_assert(__builtin_offsetof(JOB_INFO_2W,pDatatype)==24,"JOB_INFO_2W.pDatatype");
_Static_assert(__builtin_offsetof(JOB_INFO_2W,pPrintProcessor)==28,"JOB_INFO_2W.pPrintProcessor");
_Static_assert(__builtin_offsetof(JOB_INFO_2W,pParameters)==32,"JOB_INFO_2W.pParameters");
_Static_assert(__builtin_offsetof(JOB_INFO_2W,pDriverName)==36,"JOB_INFO_2W.pDriverName");
_Static_assert(__builtin_offsetof(JOB_INFO_2W,pDevMode)==40,"JOB_INFO_2W.pDevMode");
_Static_assert(__builtin_offsetof(JOB_INFO_2W,pStatus)==44,"JOB_INFO_2W.pStatus");
_Static_assert(__builtin_offsetof(JOB_INFO_2W,pSecurityDescriptor)==48,"JOB_INFO_2W.pSecurityDescriptor");
_Static_assert(__builtin_offsetof(JOB_INFO_2W,Status)==52,"JOB_INFO_2W.Status");
_Static_assert(__builtin_offsetof(JOB_INFO_2W,Priority)==56,"JOB_INFO_2W.Priority");
_Static_assert(__builtin_offsetof(JOB_INFO_2W,Position)==60,"JOB_INFO_2W.Position");
_Static_assert(__builtin_offsetof(JOB_INFO_2W,StartTime)==64,"JOB_INFO_2W.StartTime");
_Static_assert(__builtin_offsetof(JOB_INFO_2W,UntilTime)==68,"JOB_INFO_2W.UntilTime");
_Static_assert(__builtin_offsetof(JOB_INFO_2W,TotalPages)==72,"JOB_INFO_2W.TotalPages");
_Static_assert(__builtin_offsetof(JOB_INFO_2W,Size)==76,"JOB_INFO_2W.Size");
_Static_assert(__builtin_offsetof(JOB_INFO_2W,Submitted)==80,"JOB_INFO_2W.Submitted");
_Static_assert(__builtin_offsetof(JOB_INFO_2W,Time)==96,"JOB_INFO_2W.Time");
_Static_assert(__builtin_offsetof(JOB_INFO_2W,PagesPrinted)==100,"JOB_INFO_2W.PagesPrinted");
#endif

_Static_assert(CIUKI_POWER_HIBERNATE == 11u, "hibernate operation");
_Static_assert(CIUKI_POWER_CAN_HIBERNATE == 32u, "hibernate capability");
_Static_assert(CIUKI_DISPLAY_SET_REFRESH == 6u, "set refresh operation");

/* XF-6: installed ZIP header. Literal i686 oracle; no wire pointers. */
/* fx-zipopen adds a function only; no records or numeric constants. */
_Static_assert(__builtin_types_compatible_p(__typeof__(&ciukizip_extract_stream),
               int (*)(ciukizip *, const char *, int (*)(void *, const void *, size_t), void *, uint64_t *)),
               "ZIP streaming extraction signature");
/* fx-extractprogress adds a function only (the extra-field modification time); no records or constants. Its round 4
 * added the local header's DOS time (uint32_t *local_dos, ciukizip.h; UnZip 6.0 precedence);
 * fx-explorerperf round 5 brings this check to it. */
_Static_assert(__builtin_types_compatible_p(__typeof__(&ciukizip_entry_mtime),
               int (*)(ciukizip *, int64_t *, int *, uint32_t *)),
               "ZIP entry modification time signature");
_Static_assert(CIUKIZIP_NAME_MAX==1024,"ZIP name bound");
_Static_assert(CIUKIZIP_OK==0,"ZIP OK");
_Static_assert(CIUKIZIP_E_PARAM==-1,"ZIP E_PARAM");
_Static_assert(CIUKIZIP_E_IO==-2,"ZIP E_IO");
_Static_assert(CIUKIZIP_E_FORMAT==-3,"ZIP E_FORMAT");
_Static_assert(CIUKIZIP_E_NOTFOUND==-4,"ZIP E_NOTFOUND");
_Static_assert(CIUKIZIP_E_END==-5,"ZIP E_END");
_Static_assert(CIUKIZIP_E_NOMEM==-6,"ZIP E_NOMEM");
_Static_assert(CIUKIZIP_E_LIMIT==-7,"ZIP E_LIMIT");
_Static_assert(CIUKIZIP_E_TOOBIG==-8,"ZIP E_TOOBIG");
_Static_assert(CIUKIZIP_E_BOMB==-9,"ZIP E_BOMB");
_Static_assert(CIUKIZIP_E_CRC==-10,"ZIP E_CRC");
_Static_assert(CIUKIZIP_E_ENCRYPTED==-11,"ZIP E_ENCRYPTED");
_Static_assert(CIUKIZIP_E_BADPASSWORD==-12,"ZIP E_BADPASSWORD");
_Static_assert(CIUKIZIP_E_LEGACY_METHOD==-13,"ZIP E_LEGACY_METHOD");
_Static_assert(CIUKIZIP_E_METHOD==-14,"ZIP E_METHOD");
_Static_assert(CIUKIZIP_E_UNSAFE_NAME==-15,"ZIP E_UNSAFE_NAME");
#if defined(__i386__)
_Static_assert(sizeof(ciukizip_limits)==28,"ZIP limits size");
_Static_assert(_Alignof(ciukizip_limits)==4,"ZIP limits alignment");
_Static_assert(__builtin_offsetof(ciukizip_limits,max_entries)==0,"ZIP limits.max_entries");
_Static_assert(__builtin_offsetof(ciukizip_limits,max_entry_size)==4,"ZIP limits.max_entry_size");
_Static_assert(__builtin_offsetof(ciukizip_limits,max_total_size)==12,"ZIP limits.max_total_size");
_Static_assert(__builtin_offsetof(ciukizip_limits,max_ratio)==20,"ZIP limits.max_ratio");
_Static_assert(__builtin_offsetof(ciukizip_limits,allow_unsafe_names)==24,"ZIP limits.allow_unsafe_names");
_Static_assert(sizeof(ciukizip_source)==16,"ZIP source size");
_Static_assert(_Alignof(ciukizip_source)==4,"ZIP source alignment");
_Static_assert(__builtin_offsetof(ciukizip_source,read)==0,"ZIP source.read");
_Static_assert(__builtin_offsetof(ciukizip_source,ctx)==4,"ZIP source.ctx");
_Static_assert(__builtin_offsetof(ciukizip_source,size)==8,"ZIP source.size");
_Static_assert(sizeof(ciukizip_entry)==1096,"ZIP entry size");
_Static_assert(_Alignof(ciukizip_entry)==4,"ZIP entry alignment");
_Static_assert(__builtin_offsetof(ciukizip_entry,name)==0,"ZIP entry.name");
_Static_assert(__builtin_offsetof(ciukizip_entry,compressed_size)==1028,"ZIP entry.compressed_size");
_Static_assert(__builtin_offsetof(ciukizip_entry,uncompressed_size)==1036,"ZIP entry.uncompressed_size");
_Static_assert(__builtin_offsetof(ciukizip_entry,crc32)==1044,"ZIP entry.crc32");
_Static_assert(__builtin_offsetof(ciukizip_entry,method)==1048,"ZIP entry.method");
_Static_assert(__builtin_offsetof(ciukizip_entry,flags)==1050,"ZIP entry.flags");
_Static_assert(__builtin_offsetof(ciukizip_entry,external_attr)==1052,"ZIP entry.external_attr");
_Static_assert(__builtin_offsetof(ciukizip_entry,dos_date)==1056,"ZIP entry.dos_date");
_Static_assert(__builtin_offsetof(ciukizip_entry,year)==1060,"ZIP entry.year");
_Static_assert(__builtin_offsetof(ciukizip_entry,mon)==1064,"ZIP entry.mon");
_Static_assert(__builtin_offsetof(ciukizip_entry,mday)==1068,"ZIP entry.mday");
_Static_assert(__builtin_offsetof(ciukizip_entry,hour)==1072,"ZIP entry.hour");
_Static_assert(__builtin_offsetof(ciukizip_entry,min)==1076,"ZIP entry.min");
_Static_assert(__builtin_offsetof(ciukizip_entry,sec)==1080,"ZIP entry.sec");
_Static_assert(__builtin_offsetof(ciukizip_entry,is_dir)==1084,"ZIP entry.is_dir");
_Static_assert(__builtin_offsetof(ciukizip_entry,encrypted)==1088,"ZIP entry.encrypted");
_Static_assert(__builtin_offsetof(ciukizip_entry,name_safe)==1092,"ZIP entry.name_safe");
#endif

_Static_assert(W32_SVC_NATIVE_IDENTITY==12u,"native identity action");
_Static_assert(sizeof(struct ciuki_w32_native_identity)==268,"native identity extent");
_Static_assert(__builtin_offsetof(struct ciuki_w32_native_identity,pid)==0,"native identity pid");
_Static_assert(__builtin_offsetof(struct ciuki_w32_native_identity,endpoint)==4,"native identity endpoint");
_Static_assert(__builtin_offsetof(struct ciuki_w32_native_identity,path)==8,"native identity path");
#include "../../sdk/win32/include/w32/dxlevel.h"
/* fx-dxextras: the declared DirectX level (DX81Redist dxver.inf 4.08.01.0881)
 * and the DirectXSetupGetVersion words derived from it. */
_Static_assert(W32_DX_VERSION_MAJOR==4u&&W32_DX_VERSION_MINOR==8u&&W32_DX_VERSION_BUILD==1u&&W32_DX_VERSION_REVISION==881u,"fx-dxextras DirectX 4.08.01.0881");
_Static_assert(W32_DX_VERSION_HIGH==0x00040008u&&W32_DX_SETUP_REVISION==0x00010371u,"fx-dxextras DirectXSetupGetVersion");
_Static_assert(W32_DX_INSTALLED_LEVEL==8u,"fx-dxextras InstalledVersion level");
_Static_assert(sizeof(W32_DX_VERSION_STRING)==13&&sizeof(W32_DX_GM_COLLECTION_PATH)==39,"fx-dxextras DirectX strings");
