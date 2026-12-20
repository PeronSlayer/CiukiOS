/* SPDX-License-Identifier: GPL-2.0-only
 * Complete v6.1.100 external encoders on independent I2C register fixtures.
 * Compiled in the host module namespace; no replacement encoder logic. */
#include <ciuki_nv61_linux.h>
#include <drm/drm_device.h>
#include <drm/drm_drv.h>
#include <drm/drm_encoder_slave.h>
#include <drm/drm_crtc.h>
#include <drm/drm_connector.h>
#include <drm/drm_mode_config.h>
#include <drm/drm_modes.h>
#include <drm/drm_probe_helper.h>
#include <linuxdrm.h>
#include "nv30_port_linux.h"
#define ECHECK(c) do { if (!(c)) return -__LINE__; } while (0)
int ldrm_init_nv61_ch7006_drv(void);
int ldrm_init_nv61_sil164_drv(void);
void ldrm_exit_nv61_ch7006_drv(void);
void ldrm_exit_nv61_sil164_drv(void);
static u8 registers[128][256], selected[128];
static unsigned transfers, writes;
static bool dual_present;
static int i2c_error;
static int xfer(struct i2c_adapter *a, struct i2c_msg *m, int count)
{
    (void)a; transfers++;
    if (i2c_error) return i2c_error;
    for (int i=0;i<count;i++) {
        if (m[i].addr!=0x75 && m[i].addr!=0x38 && !(dual_present && m[i].addr==0x39)) return -ENXIO;
        ECHECK(m[i].len<=2);
        if (m[i].flags&I2C_M_RD) {
            ECHECK(m[i].len==1); m[i].buf[0]=registers[m[i].addr][selected[m[i].addr]];
        } else if (m[i].len) {
            selected[m[i].addr]=m[i].buf[0];
            if (m[i].len==2) {registers[m[i].addr][m[i].buf[0]]=m[i].buf[1];writes++;}
        }
    }
    return count;
}
static const struct i2c_algorithm algo={.master_xfer=xfer};
static const struct drm_driver driver={.driver_features=DRIVER_MODESET,.name="nv61-encoder-test"};
static void connector_destroy(struct drm_connector *c) {drm_connector_cleanup(c);}
static const struct drm_connector_funcs connector_funcs={.destroy=connector_destroy};
static int encoder_case(struct drm_device *dev, const char *name, u16 address, bool dual)
{
    struct i2c_adapter a={.name="nv61-encoder-fixture",.algo=&algo};
    struct i2c_board_info info={.addr=address};strscpy(info.type,name,sizeof(info.type));
    ECHECK(!i2c_add_adapter(&a));dual_present=dual;transfers=writes=0;
    struct drm_connector connector={0};
    ECHECK(!drm_connector_init(dev,&connector,&connector_funcs,DRM_MODE_CONNECTOR_TV));
    struct drm_crtc crtc={.mode.clock=dual?200000:65000};
    struct drm_encoder_slave enc={.base={.dev=dev,.crtc=&crtc}};
    ECHECK(!drm_i2c_encoder_init(dev,&enc,&a,&info) && enc.bus_priv && enc.slave_priv && enc.slave_funcs);
    ECHECK(PTR_ERR(i2c_new_client_device(&a,&info))==-EBUSY);
    ECHECK(!enc.slave_funcs->create_resources(&enc.base,&connector));
    enc.slave_funcs->save(&enc.base);enc.slave_funcs->dpms(&enc.base,DRM_MODE_DPMS_OFF);
    enc.slave_funcs->restore(&enc.base);
    mutex_lock(&dev->mode_config.mutex);
    int modes=enc.slave_funcs->get_modes(&enc.base,&connector);
    mutex_unlock(&dev->mode_config.mutex);
    if (address==0x75) {
        ECHECK(modes>0 && !list_empty(&connector.probed_modes));
        struct drm_display_mode *m=list_first_entry(&connector.probed_modes,struct drm_display_mode,head);
        struct drm_display_mode adjusted=*m;
        ECHECK(enc.slave_funcs->mode_fixup(&enc.base,m,&adjusted));
        enc.slave_funcs->mode_set(&enc.base,m,&adjusted);
    } else {
        struct drm_display_mode mode={.clock=dual?200000:65000};
        ECHECK(enc.slave_funcs->mode_valid(&enc.base,&mode)==MODE_OK);
        enc.slave_funcs->mode_set(&enc.base,&mode,&mode);
        mode.clock=31000;ECHECK(enc.slave_funcs->mode_valid(&enc.base,&mode)==MODE_CLOCK_LOW);
        mode.clock=331000;ECHECK(enc.slave_funcs->mode_valid(&enc.base,&mode)==MODE_CLOCK_HIGH);
        if (!dual) {mode.clock=200000;ECHECK(enc.slave_funcs->mode_valid(&enc.base,&mode)==MODE_CLOCK_HIGH);}
        ECHECK(!!(registers[0x38][0xd]&0x10)==dual);
    }
    enc.slave_funcs->dpms(&enc.base,DRM_MODE_DPMS_ON);ECHECK(transfers && writes);
    enc.slave_funcs->destroy(&enc.base);ECHECK(!enc.bus_priv && list_empty(&a.ldrm_clients));
    drm_connector_cleanup(&connector);i2c_del_adapter(&a);
    return 0;
}
int nv61_test_encoders(void *unused)
{
    (void)unused;
    struct device parent={.init_name="nv61-encoder-parent"};device_initialize(&parent);
    struct drm_device *dev=drm_dev_alloc(&driver,&parent);ECHECK(!IS_ERR(dev));
    ECHECK(!drmm_mode_config_init(dev));
    ECHECK(!ldrm_init_nv61_ch7006_drv() && !ldrm_init_nv61_sil164_drv());
    registers[0x75][0x25]=0x20;
    for(unsigned a=0x38;a<=0x39;a++) {registers[a][0]=1;registers[a][2]=6;}
    ECHECK(!encoder_case(dev,"ch7006",0x75,false));
    ECHECK(!encoder_case(dev,"sil164",0x38,false));
    ECHECK(!encoder_case(dev,"sil164",0x38,true));
    /* Original silicon-ID probe rejects a bus error. The client survives
     * unbound, then the original driver can bind it after clean detach. */
    struct i2c_adapter a={.name="nv61-encoder-refusal",.algo=&algo};
    struct i2c_board_info info={I2C_BOARD_INFO("sil164",0x38)};
    ECHECK(!i2c_add_adapter(&a));i2c_error=-ENXIO;
    struct i2c_client *c=i2c_new_client_device(&a,&info);
    ECHECK(!IS_ERR(c) && !i2c_client_has_driver(c));i2c_error=0;
    ldrm_exit_nv61_sil164_drv();ECHECK(!ldrm_init_nv61_sil164_drv() && i2c_client_has_driver(c));
    i2c_del_adapter(&a);
    ldrm_exit_nv61_sil164_drv();ldrm_exit_nv61_ch7006_drv();
    drm_dev_put(dev);put_device(&parent);
    return 0;
}

int nv61_test_encoders_failure(void *opaque)
{
    const struct nv30t_encoder_failure *test=opaque;
    struct device parent={.init_name="nv61-encoder-oom"};device_initialize(&parent);
    struct drm_device *dev=drm_dev_alloc(&driver,&parent);ECHECK(!IS_ERR(dev));
    ECHECK(!drmm_mode_config_init(dev));
    ECHECK(!ldrm_init_nv61_ch7006_drv());
    struct i2c_adapter a={.name="nv61-encoder-oom",.algo=&algo};ECHECK(!i2c_add_adapter(&a));
    struct drm_connector connector={0};
    ECHECK(!drm_connector_init(dev,&connector,&connector_funcs,DRM_MODE_CONNECTOR_TV));
    struct drm_crtc crtc={.mode.clock=65000};
    struct drm_encoder_slave enc={.base={.dev=dev,.crtc=&crtc}};
    struct i2c_board_info info={I2C_BOARD_INFO("ch7006",0x75)};
    if (!test->phase) test->fail_after(test->point);
    int ret=drm_i2c_encoder_init(dev,&enc,&a,&info);
    if (!test->phase) test->fail_after(0);
    if (ret) ECHECK(!test->phase && (ret==-ENODEV || ret==-ENOMEM) &&
                    !enc.bus_priv && !enc.slave_priv && !enc.slave_funcs);
    if (!ret) {
        if (test->phase) {
            test->fail_after(test->point);
            ret=enc.slave_funcs->create_resources(&enc.base,&connector);
            if (!ret) {
                mutex_lock(&dev->mode_config.mutex);
                ret=enc.slave_funcs->get_modes(&enc.base,&connector);
                mutex_unlock(&dev->mode_config.mutex);
            }
            test->fail_after(0);
            ECHECK(ret==-ENOMEM || ret>0);
        }
        enc.slave_funcs->destroy(&enc.base);
    }
    ECHECK(list_empty(&a.ldrm_clients));
    drm_connector_cleanup(&connector);i2c_del_adapter(&a);
    ldrm_exit_nv61_ch7006_drv();drm_dev_put(dev);put_device(&parent);
    return 0;
}
#undef ECHECK
