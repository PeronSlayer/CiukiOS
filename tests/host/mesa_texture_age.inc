/* SPDX-License-Identifier: MIT
 * Independent command fixtures for fx-hlslow's kernel reader ages. */
static unsigned age_commands(drm_savage_cmd_header_t *cmd,const struct mesa_drm_config *c,
                             uint32_t address,unsigned second)
{
    memset(cmd,0,40*sizeof(*cmd));
    unsigned at=0;
    if(c->chipset==2) {
        cmd[0].state.cmd=SAVAGE_CMD_STATE;cmd[0].state.global=1;
        cmd[0].state.start=0x18;cmd[0].state.count=5;
        uint32_t *r=(uint32_t *)(cmd+1);
        r[2]=address;r[3]=6u|(6u<<8)|(3u<<16);r[4]=1u<<16;
        at=4;
        cmd[at].state.cmd=SAVAGE_CMD_STATE;cmd[at].state.start=0x20;cmd[at].state.count=25;
    } else {
        cmd[0].state.cmd=SAVAGE_CMD_STATE;cmd[0].state.global=1;
        cmd[0].state.start=0x1e;cmd[0].state.count=28;
    }
    unsigned start=cmd[at].state.start,n=cmd[at].state.count;
    uint32_t *r=(uint32_t *)(cmd+at+1);
    if(c->chipset!=2) {
        r[0x22-start]=address;r[0x23-start]=c->texture+0x10002;
        r[0x20-start]=4u|(2u<<12);r[0x21-start]=4u|(2u<<12);
        r[0x27-start]=6u|(6u<<4)|(3u<<8)|(1u<<25);
        if(second) r[0x27-start]|=(6u<<12)|(6u<<16)|(3u<<20)|(1u<<26);
    }
    r[0x33-start]=(c->depth>>11)|(20u<<25)|0x80000000u;
    r[0x34-start]=((c->back>>11)<<8)|20u|0x80000000u;
    at+=1+(n+1)/2;
    cmd[at].prim.cmd=SAVAGE_CMD_VB_PRIM;cmd[at].prim.prim=SAVAGE_PRIM_TRILIST;cmd[at].prim.count=3;
    return at+1;
}
static void texture_tickets(void)
{
    for(unsigned chip=2;chip<=7;chip+=5) for(unsigned agp=0;agp<2;agp++) {
        struct mock m={.s3d=chip==2};struct mesa_drm_config c=layout();c.chipset=chip;
        c.agp_texture=0xe0000000;c.agp_texture_bytes=0x200000;
        struct mesa_drm_host host={&m,allocate,deallocate,submit,async_tail,async_wait,submit_more,NULL,NULL};
        m.drm=mesa_drm_create(&host,&c);assert(m.drm && !mesa_drm_start(m.drm));
        uint64_t ticket=99;
        assert(!mesa_drm_texture_ticket(m.drm,agp,0x2000,4,&ticket) && !ticket);
        assert(mesa_drm_texture_ticket(m.drm,agp,UINT32_MAX,4,&ticket)==-22);
        assert(mesa_drm_texture_ticket(m.drm,agp,0,0,&ticket)==-22);
        drm_savage_cmd_header_t cmd[40];uint32_t vertices[30]={0};
        struct drm_clip_rect box={0,0,640,480};
        uint32_t base=(agp?c.agp_texture:c.texture)+0x2000;
        unsigned n=age_commands(cmd,&c,base|(agp?3u:2u),chip==7);
        drm_savage_cmdbuf_t b={.cmd_addr=cmd,.size=n,.vb_addr=vertices,.vb_size=sizeof(vertices),
            .vb_stride=chip==2?8u:10u,.box_addr=&box,.nbox=1};
        assert(!control(&m,DRM_SAVAGE_BCI_CMDBUF,&b,sizeof(b)));
        uint64_t first=m.submits;
        if(mesa_drm_texture_ticket(m.drm,agp,0x2000+20480,4,&ticket) || ticket!=first)
            fprintf(stderr,"age fixture chip=%u agp=%u first=%llu age=%llu desc=%08x ctl=%08x\n",chip,agp,
                (unsigned long long)first,(unsigned long long)ticket,m.state[chip==2?0x1b:0x27],m.state[chip==2?0x1c:0x20]);
        assert(!mesa_drm_texture_ticket(m.drm,agp,0x2000+20480,4,&ticket) && ticket==first);
        assert(!mesa_drm_texture_ticket(m.drm,agp,0x2000+24576,4,&ticket) && !ticket);
        if(chip==7) assert(!mesa_drm_texture_ticket(m.drm,false,0x10000,4,&ticket) && ticket==first);
        /* An unrelated range is read by a later command buffer. The first
         * range's upload must wait for the older prefix, not this tail. */
        b.size=age_commands(cmd,&c,c.texture+0x20002,0);
        assert(!control(&m,DRM_SAVAGE_BCI_CMDBUF,&b,sizeof(b)) && m.submits>first);
        assert(!mesa_drm_texture_ticket(m.drm,agp,0x2000,4,&ticket) && ticket==first);
        assert(!async_wait(&m,ticket) && m.completed_ticket==first && m.completed_ticket<m.submits);
        /* No STATE in the next buffer: inherited enabled footprints still
         * acquire the next ticket, even when a later command is refused. */
        memset(cmd,0,sizeof(cmd));cmd[0].prim.cmd=SAVAGE_CMD_VB_PRIM;
        cmd[0].prim.prim=SAVAGE_PRIM_TRILIST;cmd[0].prim.count=3;
        cmd[1].cmd.cmd=255;b.size=2;
        assert(control(&m,DRM_SAVAGE_BCI_CMDBUF,&b,sizeof(b))==-22);
        assert(!mesa_drm_texture_ticket(m.drm,false,0x20000+20480,4,&ticket) && ticket==m.submits);
        /* A byte range crossing a page boundary considers both ages. */
        assert(!mesa_drm_texture_ticket(m.drm,false,0x1ffff,2,&ticket) && ticket==m.submits);
        /* fx-hllight: a GPU-ordered copy queued into a range ages exactly
         * its pages to the copy's ticket, so a later CPU write of them waits
         * for the copy; an older ticket never lowers an age. */
        uint64_t next=0,copy=m.submits+3;
        assert(!mesa_drm_texture_ticket(m.drm,agp,0x4000,4,&next));
        assert(!mesa_drm_texture_written(m.drm,agp,0x2000,8192,copy));
        assert(!mesa_drm_texture_ticket(m.drm,agp,0x2000,4,&ticket) && ticket==copy);
        assert(!mesa_drm_texture_ticket(m.drm,agp,0x3ffc,4,&ticket) && ticket==copy);
        assert(!mesa_drm_texture_ticket(m.drm,agp,0x4000,4,&ticket) && ticket==next && next<copy);
        assert(!mesa_drm_texture_ticket(m.drm,agp,0x1ffc,8,&ticket) && ticket==copy);
        assert(!mesa_drm_texture_written(m.drm,agp,0x2000,4,1));
        assert(!mesa_drm_texture_ticket(m.drm,agp,0x2000,4,&ticket) && ticket==copy);
        assert(mesa_drm_texture_written(m.drm,agp,0x2000,0,copy)==-22);
        assert(mesa_drm_texture_written(m.drm,agp,0x2000,4,0)==-22);
        assert(mesa_drm_texture_written(m.drm,agp,UINT32_MAX,4,copy)==-22);
        assert(mesa_drm_texture_written(NULL,agp,0x2000,4,copy)==-22);
        mesa_drm_destroy(m.drm);
    }
    puts("fx-hlslow texture reader tickets: S3D/S4, both heaps/units, mip tails, untouched storage, unrelated later work, inherited state, rejected prefixes and crossing ranges; fx-hllight copy ages PASS");
}
