"""Verified, explicit platform changes to complete netport2 donor units."""
from pathlib import Path
import hashlib
import json

ROOT = Path(__file__).resolve().parents[4]


def prepare(output):
    donor = ROOT / 'third_party/linux-netport2-6.12'
    records = json.loads((donor / 'UPSTREAM.json').read_text())['files']
    for record in records:
        if hashlib.sha256((donor / record['path']).read_bytes()).hexdigest() != record['sha256']:
            raise ValueError(f'changed netport2 donor: {record["path"]}')
    patches = {
        '3com/3c515.c': [
            ('#define TX_RING_SIZE\t16', '#define TX_RING_SIZE\t4'),
            ('#define RX_RING_SIZE\t16', '#define RX_RING_SIZE\t8'),
            ('struct boom_rx_desc rx_ring[RX_RING_SIZE];', 'struct boom_rx_desc *rx_ring;'),
            ('struct boom_tx_desc tx_ring[TX_RING_SIZE];', 'struct boom_tx_desc *tx_ring;'),
            ('\t\t\t\tif (inl(ioaddr + DownListPtr) == isa_virt_to_bus(&lp->tx_ring[entry]))',
             '\t\t\t\tu32 ciuki_cursor=inl(ioaddr + DownListPtr);\n'
             '\t\t\t\tif (nlc_linux_active->core.fault) { spin_unlock(&lp->lock); return IRQ_HANDLED; }\n'
             '\t\t\t\tif (ciuki_cursor == isa_virt_to_bus(&lp->tx_ring[entry]))'),
            ('\twhile ((rx_status = vp->rx_ring[entry].status) & RxDComplete) {',
             '\tunsigned ciuki_budget=RX_RING_SIZE;\n\twhile (ciuki_budget--) {\n'
             '\t\tif (vp->cur_rx-vp->dirty_rx>=RX_RING_SIZE) break;\n'
             '\t\tnlc_dma_barrier();\n\t\tif (!((rx_status=vp->rx_ring[entry].status)&RxDComplete)) break;'),
            ('\t\teeprom[i] = inw(ioaddr + Wn0EepromData);',
             '\t\tif (timer<0) { nlc_linux_warn(true); return -EIO; }\n\t\teeprom[i] = inw(ioaddr + Wn0EepromData);'),
            ('\tif (inw(ioaddr + Wn0EepromData) != 0x6d50) {',
             '\tif (timer<0) { nlc_linux_warn(true); return 0; }\n\tif (inw(ioaddr + Wn0EepromData) != 0x6d50) {'),
            ('\twhile ((rx_status = inw(ioaddr + RxStatus)) > 0) {',
             '\tunsigned ciuki_budget=8;\n\twhile (ciuki_budget-- && (rx_status = inw(ioaddr + RxStatus)) > 0) {'),
            ('\t\t\tshort pkt_len = rx_status & 0x1fff;',
             '\t\t\tshort pkt_len = rx_status & 0x1fff;\n'
             '\t\t\tif (pkt_len<ETH_HLEN || pkt_len>NET_FRAME_MAX) { outw(RxDiscard,ioaddr+EL3_CMD); dev->stats.rx_length_errors++; dev->stats.rx_errors++; continue; }', 1),
        ],
        '8390/lib8390.c': [
            ('\t\tcurrent_offset = this_frame << 8;',
             '\t\tif (rxing_page<ei_local->rx_start_page || rxing_page>=ei_local->stop_page ||\n'
             '\t\t    this_frame<ei_local->rx_start_page || this_frame>=ei_local->stop_page) { nlc_linux_warn(true); return; }\n'
             '\t\tcurrent_offset = this_frame << 8;'),
            ('pkt_len > 1518', 'pkt_len > NET_FRAME_MAX'),
        ],
        '8390/ne.c': [
            ('\t\t\tnetdev_err(dev, "ne_reset_8390() did not complete.\\n");',
             '\t\t\tnlc_linux_warn(true);\n\t\t\tnetdev_err(dev, "ne_reset_8390() did not complete.\\n");'),
            ('\t\t\tnetdev_warn(dev, "timeout waiting for Tx RDC.\\n");',
             '\t\t\tnlc_linux_warn(true); return;'),
        ],
        '3com/3c509.c': [
            ('\twhile ((rx_status = inw(ioaddr + RX_STATUS)) > 0) {',
             '\tunsigned ciuki_budget=8;\n\twhile (ciuki_budget-- && (rx_status = inw(ioaddr + RX_STATUS)) > 0) {'),
            ('\t\t\tshort pkt_len = rx_status & 0x7ff;',
             '\t\t\tshort pkt_len = rx_status & 0x7ff;\n'
             '\t\t\tif (pkt_len<ETH_HLEN || pkt_len>NET_FRAME_MAX) { outw(RxDiscard,ioaddr+EL3_CMD); dev->stats.rx_length_errors++; dev->stats.rx_errors++; continue; }'),
            ('\t\twhile (inw(ioaddr + EL3_STATUS) & 0x1000)',
             '\t\tunsigned ciuki_wait=0;\n\t\twhile (inw(ioaddr + EL3_STATUS) & 0x1000)\n'
             '\t\t\tif (++ciuki_wait>1000) { nlc_linux_warn(true); return -EIO; } else'),
        ],
        'marvell/skge.c': [
            ('\t{ PCI_DEVICE(PCI_VENDOR_ID_DLINK, 0x4302) },\t  /* D-Link DGE-530T Rev C1 */\n', ''),
            ('#define DEFAULT_TX_RING_SIZE\t128', '#define DEFAULT_TX_RING_SIZE\t8'),
            ('#define DEFAULT_RX_RING_SIZE\t512', '#define DEFAULT_RX_RING_SIZE\t4'),
            ('#define TX_LOW_WATER\t\t(MAX_SKB_FRAGS + 1)', '#define TX_LOW_WATER\t\t1'),
            ('\tBUG_ON(skge->dma & 7);', '\tif (skge->dma & 7) { nlc_linux_warn(true); return -EIO; }'),
            ('\tBUG_ON(skge->tx_ring.to_use != skge->tx_ring.to_clean);', '\tif (skge->tx_ring.to_use != skge->tx_ring.to_clean) { nlc_linux_warn(true); return -EIO; }'),
            ('\tBUG_ON(td->control & BMU_OWN);', '\tif (td->control & BMU_OWN) { nlc_linux_warn(true); return NETDEV_TX_BUSY; }'),
            ('\t\t\tBUG_ON(tf->control & BMU_OWN);', '\t\t\tif (tf->control & BMU_OWN) { nlc_linux_warn(true); return NETDEV_TX_OK; }'),
            ('\tdo {\n\t\tpci_read_config_word(pdev, cap + PCI_VPD_ADDR, &offset);\n\t} while (!(offset & PCI_VPD_ADDR_F));',
             '\tif (!nlc_linux_vpd_wait(pdev,cap,true)) return U32_MAX;'),
            ('\tdo {\n\t\tpci_read_config_word(pdev, cap + PCI_VPD_ADDR, &offset);\n\t} while (offset & PCI_VPD_ADDR_F);',
             '\tif (!nlc_linux_vpd_wait(pdev,cap,false)) return;'),
            ('\t\t\t++work_done;\n\t\t}\n\t}\n\tring->to_clean = e;',
             '\t\t}\n\t\t++work_done;\n\t}\n\tring->to_clean = e;'),
            ('pr_warn("%s: phy write timeout\\n", hw->dev[port]->name);',
             'nlc_linux_warn(true); pr_warn("%s: phy write timeout\\n", hw->dev[port]->name);'),
            ('\tif (__gm_phy_read(hw, port, reg, &v))\n\t\tpr_warn("%s: phy read timeout\\n", hw->dev[port]->name);',
             '\tif (__gm_phy_read(hw, port, reg, &v)) { nlc_linux_warn(true);\n\t\tpr_warn("%s: phy read timeout\\n", hw->dev[port]->name); }'),
        ],
        'realtek/8139cp.c': [
            ('#define CP_RX_RING_SIZE\t\t64', '#define CP_RX_RING_SIZE\t\t8'),
            ('#define CP_TX_RING_SIZE\t\t64', '#define CP_TX_RING_SIZE\t\t4'),
            ('\t\tBUG_ON(!skb);', '\t\tif (!skb) { nlc_linux_warn(true); return rx; }', 1),
            ('\t\tBUG_ON(!skb);', '\t\tif (!skb) { nlc_linux_warn(true); return; }', 1),
            ('\t\tBUG();', '\t\tnlc_linux_warn(true); return;'),
            ('\tBUG_ON(i != CP_NUM_STATS);', '\tif (i != CP_NUM_STATS) { nlc_linux_warn(true); return; }'),
            ('netdev_err(cp->dev, "hardware reset timeout\\n");', 'nlc_linux_warn(true); netdev_err(cp->dev, "hardware reset timeout\\n");'),
        ],
        'natsemi/natsemi.c': [
            ('(mdio_read(dev, MII_PHYSID1) << 16)', '((u32)mdio_read(dev, MII_PHYSID1) << 16)'),
            ('for (i = (1 << (len-1)); i; i >>= 1)', 'for (i = (1u << (len-1)); i; i >>= 1)'),
            ('#define TX_RING_SIZE\t16', '#define TX_RING_SIZE\t4'),
            ('#define TX_QUEUE_LEN\t10', '#define TX_QUEUE_LEN\t4'),
            ('#define RX_RING_SIZE\t32', '#define RX_RING_SIZE\t8'),
            ('\t\tBUG_ON(!np->hands_off);', '\t\tif (!np->hands_off) { nlc_linux_warn(true); rtnl_unlock(); return -EIO; }'),
        ],
        'smsc/epic100.c': [
            ('#define TX_RING_SIZE\t256', '#define TX_RING_SIZE\t4'),
            ('#define TX_QUEUE_LEN\t240', '#define TX_QUEUE_LEN\t4'),
            ('#define RX_RING_SIZE\t256', '#define RX_RING_SIZE\t8'),
        ],
    }
    patches['marvell/sky2.c'] = [
        ('\tu32 status = sky2_read32(hw, B0_Y2_SP_EISR);',
         '\tu32 status = sky2_read32(hw, B0_Y2_SP_EISR);\n'
         '\tif ((status&Y2_IS_IRQ_PHY2) && !hw->dev[1]) { nlc_linux_warn(true); return 0; }'),
        ('\t\t\t\tpr_warn("unknown status opcode 0x%x\\n", opcode);',
         '\t\t\t\tpr_warn("unknown status opcode 0x%x\\n", opcode);\n'
         '\t\t\tnlc_linux_warn(true); return work_done;'),
        ('\tstruct net_device *dev = hw->dev[port];\n\tstruct sky2_port *sky2 = netdev_priv(dev);\n\n\tif (packets == 0)\n\t\treturn;',
         '\tstruct net_device *dev = port<hw->ports ? hw->dev[port] : NULL;\n'
         '\tif (!packets) return;\n\tif (!dev) { nlc_linux_warn(true); return; }\n'
         '\tstruct sky2_port *sky2 = netdev_priv(dev);'),
        ('#define RX_LE_SIZE\t    \t1024', '#define RX_LE_SIZE\t    \t64'),
        ('#define RX_DEF_PENDING\t\tRX_MAX_PENDING', '#define RX_DEF_PENDING\t\t4'),
        ('#define TX_MAX_PENDING\t\t1024', '#define TX_MAX_PENDING\t\t15'),
        ('#define TX_DEF_PENDING\t\t63', '#define TX_DEF_PENDING\t\t15'),
        ('return max(128ul, roundup_pow_of_two(pending+1));', 'return max(16ul, roundup_pow_of_two(pending+1));'),
        ('\tBUG_ON(sky2->rx_nfrags > ARRAY_SIZE(re->frag_addr));',
         '\tif (sky2->rx_nfrags > ARRAY_SIZE(re->frag_addr)) { nlc_linux_warn(true); return 0; }'),
        ('\tBUG_ON(done >= sky2->tx_ring_size);',
         '\tif (done >= sky2->tx_ring_size ||\n'
         '\t    ((done-sky2->tx_cons)&(sky2->tx_ring_size-1)) >\n'
         '\t    ((sky2->tx_prod-sky2->tx_cons)&(sky2->tx_ring_size-1))) { nlc_linux_warn(true); return; }'),
        ('\tBUG_ON(sky2->hw->flags & SKY2_HW_NEW_LE);',
         '\tif (sky2->hw->flags & SKY2_HW_NEW_LE) { nlc_linux_warn(true); return; }'),
        ('\t\tBUG();', '\t\tnlc_linux_warn(true); return 1;'),
        ('\t\tdo {\n\t\t\tsky2_write8(hw, SK_REG(1, GMAC_CTRL), GMC_RST_SET);',
         '\t\tunsigned ciuki_retries=0;\n\t\tdo {\n'
         '\t\t\tif (++ciuki_retries>1000) { nlc_linux_warn(true); return; }\n'
         '\t\t\tsky2_write8(hw, SK_REG(1, GMAC_CTRL), GMC_RST_SET);'),
        ('\tstruct sky2_hw *hw = container_of(work, struct sky2_hw, restart_work);',
         '\tstruct sky2_hw *hw = container_of(work, struct sky2_hw, restart_work);\n'
         '\tif (nlc_linux_active && nlc_linux_active->native) { nlc_linux_warn(true); return; }'),
        ('\t\tsky2 = netdev_priv(dev);\n\t\tlength = le16_to_cpu(le->length);',
         '\t\tif (port>=hw->ports || !dev || !netif_running(dev)) { nlc_linux_warn(true); return work_done; }\n'
         '\t\tsky2 = netdev_priv(dev);\n\t\tlength = le16_to_cpu(le->length);'),
        ('\tif (to_do <= 0)\n\t\treturn work_done;',
         '\tif (idx>=hw->st_size || hw->st_idx>=hw->st_size) { nlc_linux_warn(true); return to_do; }\n'
         '\tif (to_do <= 0)\n\t\treturn work_done;'),
        ('\t\tcase OP_RXSTAT:\n\t\t\ttotal_packets[port]++;',
         '\t\tcase OP_RXSTAT:\n\t\t\t++work_done;\n\t\t\ttotal_packets[port]++;'),
        ('\t\t\tif (!skb)\n\t\t\t\tbreak;\n\n\t\t\t/* This chip reports checksum status differently */',
         '\t\t\tif (!skb) { if (work_done>=to_do) goto exit_loop; break; }\n\n'
         '\t\t\t/* This chip reports checksum status differently */'),
        ('if (++work_done >= to_do)', 'if (work_done >= to_do)'),
        ('\twhile ((idx = sky2_read16(hw, STAT_PUT_IDX)) != hw->st_idx) {',
         '\tif ((idx = sky2_read16(hw, STAT_PUT_IDX)) != hw->st_idx) {'),
        ('\t\tif (work_done >= work_limit)\n\t\t\tgoto done;',
         '\t\tif (work_done >= work_limit || hw->st_idx!=sky2_read16(hw,STAT_PUT_IDX)) { work_done=work_limit; goto done; }'),
        ('okay:\n\tif (needs_copy(re, length))',
         'okay:\n\tif (length<ETH_HLEN || length>sky2->rx_data_size || length>NET_FRAME_MAX) goto error;\n'
         '\tif (needs_copy(re, length))'),
        ('\tnetdev_warn(sky2->netdev, "receiver stop failed\\n");',
         '\tnlc_linux_warn(true);\n\tnetdev_warn(sky2->netdev, "receiver stop failed\\n");'),
    ]
    patches['broadcom/b44.c'] = [
        ('#define B44_DEF_RX_RING_PENDING\t\t200', '#define B44_DEF_RX_RING_PENDING\t\t4'),
        ('#define B44_DEF_TX_RING_PENDING\t\t(B44_TX_RING_SIZE - 1)', '#define B44_DEF_TX_RING_PENDING\t\t3'),
        ('#define B44_TX_WAKEUP_THRESH\t\t(B44_TX_RING_SIZE / 4)', '#define B44_TX_WAKEUP_THRESH\t\t1'),
        ('\t\tBUG_ON(skb == NULL);', '\t\tif (!skb) { nlc_linux_warn(true); return; }'),
        ('\tBUG_ON(!phydev);', '\tif (!phydev) { nlc_linux_warn(true); return; }'),
        ('\tif (i == timeout) {', '\tif (i == timeout) {\n\t\tnlc_linux_warn(true);'),
        ('\tcur /= sizeof(struct dma_desc);',
         '\tcur /= sizeof(struct dma_desc);\n'
         '\tif (((cur - bp->tx_cons) & (B44_TX_RING_SIZE - 1)) >\n'
         '\t    ((bp->tx_prod - bp->tx_cons) & (B44_TX_RING_SIZE - 1))) { nlc_linux_warn(true); return; }'),
        ('\tcons = bp->rx_cons;\n\n\twhile (cons != prod && budget > 0)',
         '\tcons = bp->rx_cons;\n'
         '\tif (((prod - cons) & (B44_RX_RING_SIZE - 1)) > bp->rx_pending) { nlc_linux_warn(true); return 0; }\n'
         '\n\twhile (cons != prod && budget > 0)'),
        ('\t\t/* Omit CRC. */', '\t\tif (len < ETH_FCS_LEN || len > RX_PKT_BUF_SZ - RX_PKT_OFFSET ||\n'
         '\t\t    (rh->flags & cpu_to_le16(RX_FLAG_ERRORS))) goto drop_it;\n\n\t\t/* Omit CRC. */'),
    ]
    patches['via/via-velocity.c'] = [
        ('#define RX_DESC_MIN     64', '#define RX_DESC_MIN     8'),
        ('#define RX_DESC_DEF     64', '#define RX_DESC_DEF     8'),
        ('#define TX_DESC_MIN     16', '#define TX_DESC_MIN     4'),
        ('#define TX_DESC_DEF     64', '#define TX_DESC_DEF     4'),
        ('*((u32 *) & (rd->rdesc0)) = 0;', 'rd->rdesc0.RSR = 0; rd->rdesc0.len = 0;'),
    ]
    patches['via/via-velocity.h'] = [
        ('do {}\\\n\t\twhile (BYTE_REG_BITS_IS_ON(MIBCR_MIBCLR,&((regs)->MIBCR)));',
         '(void)nlc_linux_wait_clear(&((regs)->MIBCR),MIBCR_MIBCLR,1,1000);'),
        ('while (BYTE_REG_BITS_IS_ON(MIBCR_MIBFLSH, &(vptr->mac_regs->MIBCR)));',
         'if (!nlc_linux_wait_clear(&vptr->mac_regs->MIBCR,MIBCR_MIBFLSH,1,1000)) return;'),
    ]
    for record in records:
        path = record['path']
        text = (donor / path).read_text()
        for change in patches.get(path, []):
            old, new, *count = change
            expected = 2 if path == 'realtek/8139cp.c' and 'return rx' in new else 1
            if path=='3com/3c515.c' and 'short pkt_len' in old:expected=2
            if path=='natsemi/natsemi.c' and 'MII_PHYSID1' in old:expected=2
            if text.count(old) != expected:
                raise ValueError(f'netport2 patch context changed: {path}: {old}')
            text = text.replace(old, new, count[0] if count else -1)
        if path == '3com/3c515.c':
            start=text.index('static int boomerang_rx(struct net_device *dev)\n{')
            end=text.index('\n}\n',start)
            body=text[start:end]
            old='\t\t\tshort pkt_len = rx_status & 0x1fff;'
            if body.count(old)!=1:raise ValueError('3c515 DMA RX length context changed')
            body=body.replace(old,old+'\n\t\t\tif (pkt_len<ETH_HLEN || pkt_len>NET_FRAME_MAX) { dev->stats.rx_errors++; goto ciuki_next; }')
            body=body.replace('\t\tentry = (++vp->cur_rx)', 'ciuki_next:\n\t\tif (nlc_linux_active->core.fault) return 0;\n\t\tentry = (++vp->cur_rx)')
            body=body.replace('vp->rx_ring[entry].addr = isa_virt_to_bus(skb->data);', 'vp->rx_ring[entry].addr = isa_virt_to_bus(skb->data);\n\t\t\tif (nlc_linux_active->core.fault) return 0;')
            body=body.replace('\t\tvp->rx_ring[entry].status = 0;', '\t\tif (nlc_linux_active->core.fault) return 0;\n\t\tnlc_dma_barrier();\n\t\tvp->rx_ring[entry].status = 0;')
            text=text[:start]+body+text[end:]
            old='vp->rx_ring[i].addr = isa_virt_to_bus(skb->data);'
            if text.count(old)!=1:raise ValueError('3c515 open RX mapping context changed')
            text=text.replace(old,old+'\n\t\t\tif (nlc_linux_active->core.fault) return -EIO;')
            old='vp->tx_ring[entry].addr = isa_virt_to_bus(skb->data);'
            if text.count(old)!=1:raise ValueError('3c515 TX mapping context changed')
            text=text.replace(old,old+'\n\t\tif (nlc_linux_active->core.fault) return NETDEV_TX_OK;')
        if path == 'marvell/sky2.c':
            for signature in ('static int gm_phy_write(', 'static int __gm_phy_read('):
                start = text.index(signature)
                end = text.index('\n}\n', start)
                body = text[start:end]
                if body.count('return -ETIMEDOUT;') != 1 or body.count('return -EIO;') != 1:
                    raise ValueError('sky2 MDIO timeout contexts changed')
                body = body.replace('return -ETIMEDOUT;', 'nlc_linux_warn(true); return -ETIMEDOUT;')
                body = body.replace('return -EIO;', 'nlc_linux_warn(true); return -EIO;')
                text = text[:start] + body + text[end:]
        if path == 'broadcom/b44.c':
            old = '\t\tBUG_ON(!dev->phydev);'
            if text.count(old) != 3:
                raise ValueError('b44 PHY assertions changed')
            text = text.replace(old, '\t\tif (!dev->phydev) { nlc_linux_warn(true); return -EIO; }', 2)
            text = text.replace(old, '\t\tif (!dev->phydev) { nlc_linux_warn(true); spin_unlock_irq(&bp->lock); return -EIO; }')
        if path == 'natsemi/natsemi.c':
            old = 'if (i==NATSEMI_HW_TIMEOUT) {'
            if text.count(old) != 5:
                raise ValueError('NatSemi timeout predicates changed')
            text = text.replace(old, old + '\n\t\tnlc_linux_warn(true);')
            old = '\tif (netif_msg_link(np)) {\n\t\tif (i==NATSEMI_HW_TIMEOUT) {'
            if text.count(old) != 1:
                raise ValueError('NatSemi DSP timeout context changed')
            text = text.replace(old, '\tif (i==NATSEMI_HW_TIMEOUT) nlc_linux_warn(true);\n' + old)
        target = Path(output) / 'ciuki_netport2' / path
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_text(text)
