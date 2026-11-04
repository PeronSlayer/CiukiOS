/* Snapshot only the already validated unified binding's current CDS/NLS.
 * DOS 4+ CDS begins with a 67-byte ASCIIZ path; DFV2_DRIVE is the SDA's
 * zero-based current drive. No guest execution or host cwd change. */
int dosvm_file_session(struct dosvm *v,char *out,unsigned capacity,uint32_t *page)
{
    if (!v->unified || !v->unified->bound || v->unified->dead) return -EAGAIN;
    const struct dfv2_layout *l=&v->unified->layout;
    struct dos_file_far n=l->nls[DFV2_COUNTRY],d=l->field[DFV2_DRIVE];
    uint8_t cp[2],drive;
    if (dosvm_read(v,((uint32_t)n.seg<<4)+n.off+5,cp,2) ||
        dosvm_read(v,((uint32_t)d.seg<<4)+d.off,&drive,1)) return -EFAULT;
    *page=cp[0]|(uint32_t)cp[1]<<8;
    if (!capacity) return 0;
    if (drive>=l->cds_count || drive>=26) return -EIO;
    char path[67];
    if (dosvm_read(v,((uint32_t)l->cds.seg<<4)+l->cds.off+drive*l->cds_stride,path,sizeof(path))) return -EFAULT;
    unsigned len=0;while(len<sizeof(path) && path[len])len++;
    if (len==sizeof(path) || len<3 || path[0]!='A'+drive || path[1]!=':' || path[2]!='\\') return -EIO;
    if (len>=capacity) return -ENOSPC;
    memcpy(out,path,len+1);return 0;
}
