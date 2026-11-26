/* Serialized MDIO helpers; private, no Linux ABI exports.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NETLINUX_PHY_H
#define CIUKI_NETLINUX_PHY_H
#define phydev_warn(...) ((void)0)
#define MDIO_MMD_AN 7
#define MDIO_AN_EEE_ADV 60
struct phy_device {
    struct device dev;
    void *cookie;
    int (*read)(void *,unsigned);
    int (*write)(void *,unsigned,u16);
    unsigned locks;
    int error;
    unsigned long advertising[1],supported[1];
    struct {unsigned addr;} mdio;
    u32 phy_id;
    int speed,duplex,autoneg;
    unsigned max_speed;
    bool link,started,suspended,mac_managed_pm,eee_supported,tbi;
    bool pause_rx,pause_tx;
    const void *drv;
    struct net_device *attached_dev;
    void (*adjust_link)(struct net_device *);
};
int nlc_phy_read(struct phy_device *,unsigned);
int nlc_phy_write(struct phy_device *,unsigned,u16);
void nlc_phy_lock(struct phy_device *);
void nlc_phy_unlock(struct phy_device *);
int nlc_phy_modify(struct phy_device *,unsigned,u16,u16);
int nlc_phy_select_page(struct phy_device *,int);
int nlc_phy_restore_page(struct phy_device *,int,int);
int nlc_phy_read_paged(struct phy_device *,int,unsigned);
int nlc_phy_write_paged(struct phy_device *,int,unsigned,u16);
int nlc_phy_modify_paged(struct phy_device *,int,unsigned,u16,u16);
int nlc_phy_write_mmd(struct phy_device *,int,u16,u16);
#define phy_read nlc_phy_read
#define phy_write nlc_phy_write
#define __phy_write nlc_phy_write
#define phy_lock_mdio_bus nlc_phy_lock
#define phy_unlock_mdio_bus nlc_phy_unlock
#define phy_modify nlc_phy_modify
#define __phy_modify nlc_phy_modify
#define phy_set_bits(p,r,v) nlc_phy_modify(p,r,0,v)
#define phy_clear_bits(p,r,v) nlc_phy_modify(p,r,v,0)
#define phy_select_page nlc_phy_select_page
#define phy_restore_page nlc_phy_restore_page
#define phy_read_paged nlc_phy_read_paged
#define phy_write_paged nlc_phy_write_paged
#define phy_modify_paged nlc_phy_modify_paged
#define phy_write_mmd nlc_phy_write_mmd
#define r8169_hw_phy_config nlc_r8169_hw_phy_config
#define r8169_apply_firmware nlc_r8169_apply_firmware
#define rtl8168h_2_get_adc_bias_ioffset nlc_rtl8168h_2_get_adc_bias_ioffset
#define rtl8168d_efuse_read nlc_rtl8168d_efuse_read
#define rtl8168_led_mod_ctrl nlc_rtl8168_led_mod_ctrl
#define rtl8168_get_led_mode nlc_rtl8168_get_led_mode
#define rtl8125_set_led_mode nlc_rtl8125_set_led_mode
#define rtl8125_get_led_mode nlc_rtl8125_get_led_mode
#define r8169_get_led_name nlc_r8169_get_led_name
#endif
