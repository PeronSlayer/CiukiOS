/* Production kernel half of the USER -> desktop -> kernel recovery test. */
#define MODESEAM_TEST_MAIN modeseam_chain_unused_main
#include "modeseam_test.c"
void modeseam_kernel_init(void)
{ initialize();r2_initialize(&r2_modes);other.pid=42; }
void modeseam_kernel_fault(unsigned fault)
{
    refuse_set=0;recovery_fault=0;prepare_failure=false;fail_selected_mode=0;
    if(fault){
        fail_selected_mode=0x111;
        if(fault==1 || fault==4)refuse_set=0x111;
        if(fault==2 || fault==3)recovery_fault=fault;
        if(fault==4)prepare_failure=true;
    }
}
uint32_t modeseam_kernel_call(void *record,uint32_t bytes)
{
    assert(bytes==sizeof(struct ciuki_w32_display_args));
    struct proc_thread thread={.process=&desktop};
    return (uint32_t)w32_display_call(&thread,record);
}
void modeseam_kernel_check(unsigned application)
{
    assert(device.present && frame_black());
    if(application){
        assert(display_present_active() && suspended && begun && present_provider && delegated_saved);
        assert(device.mode_id==0x117 && present_previous.mode_id==0x118);
    }else{
        assert(!display_present_active() && !suspended && !begun && !present_provider && !delegated_saved);
        assert(begins==ends && ends==completes && device.mode_id==0x118);
    }
}
void modeseam_kernel_finish(void)
{ free(aperture);free(window);free(firmware_window);aperture=window=firmware_window=NULL; }
