/* Actual ua_fault entry/cleanup through a delayed demand provider.
 * SPDX-License-Identifier: GPL-2.0-only */
#define main proc_fixture_main
#include "proc_test.c"
#undef main

static uint32_t demand_frame;
static int demand_refs, demand_error;
static uint32_t demand_page(void *o,uint32_t i) { (void)o;(void)i;return 0; }
static void demand_retain(void *o) { (void)o;demand_refs++; }
static void demand_release(void *o) { (void)o;demand_refs--; }
static int demand_fault(void *o,uint32_t i,uint32_t *frame)
{
    (void)o;(void)i;
    CHECK(g_current->page_fault_depth==1);
    g_ticks+=17;g_current->blocked_ticks+=11;
    /* A rejected nested attempt counts, without charging the outer
     * service interval twice or leaving a depth behind on early return. */
    CHECK(ua_fault(NULL,0,4)==-EFAULT);
    CHECK(g_current->page_fault_depth==1);
    *frame=demand_frame;return demand_error;
}
int main(void)
{
    ram=calloc(HOST_PAGES,PAGE_SIZE);CHECK(ram);
    controller=(struct task){.state=T_RUNNING};g_current=&controller;g_ticks=1000;
    struct uaddr u;CHECK(!ua_init(&u,0));
    struct ua_shared shared={.object=&u,.page=demand_page,.retain=demand_retain,
                            .release=demand_release,.fault=demand_fault};
    int32_t base=ua_map_shared(&u,PAGE_SIZE,PROT_READ,PROT_READ,&shared);CHECK(base>0);
    demand_frame=pmm_alloc();CHECK(demand_frame);
    CHECK(!ua_fault(&u,(uint32_t)base,4));
    CHECK(controller.page_fault_count==2 && !controller.page_fault_depth);
    CHECK(controller.page_fault_ticks==17 && controller.page_fault_blocked==11);
    CHECK(ua_revoke_shared(&u,(uint32_t)base,PAGE_SIZE,&u)>=0);
    demand_error=-EIO;CHECK(ua_fault(&u,(uint32_t)base,4)==-EIO);
    CHECK(controller.page_fault_count==4 && !controller.page_fault_depth);
    CHECK(controller.page_fault_classes.shared==2 && !controller.page_fault_classes.cow);
    CHECK(controller.page_fault_ticks==34 && controller.page_fault_blocked==22);
    CHECK(ua_fault(NULL,0,4)==-EFAULT && controller.page_fault_count==5);
    CHECK(!controller.page_fault_depth && controller.page_fault_ticks==34);
    CHECK(!ua_map_at(&u,CIUKI_MAIN_STACK_BASE,CIUKI_THREAD_STACK_DEFAULT,
                     PROT_READ|PROT_WRITE,PROT_READ|PROT_WRITE,UA_STACK,1));
    CHECK(!ua_fault(&u,CIUKI_MAIN_STACK_BASE,6));
    CHECK(!ua_map_at(&u,CIUKI_MMAP_BASE+32*PAGE_SIZE,PAGE_SIZE,
                     PROT_READ|PROT_WRITE,PROT_READ|PROT_WRITE,UA_ANON,0));
    CHECK(!ua_fault(&u,CIUKI_MMAP_BASE+32*PAGE_SIZE,6));
    CHECK(controller.page_fault_classes.stack==1 && controller.page_fault_classes.private_vm==1);
    g_current=NULL;CHECK(ua_fault(NULL,0,4)==-EFAULT);
    ua_destroy(&u);pmm_free(demand_frame);
    CHECK(!pages_used && !heap_blocks && !demand_refs);free(ram);
    puts("PASS fx-hlmenu9 production fault service: nested, delayed, rejected, no task, all resources released");
    return 0;
}
