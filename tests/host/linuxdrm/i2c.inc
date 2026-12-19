/* SPDX-License-Identifier: GPL-2.0-only
 * Explicit I2C lifetimes on the real shared layer, under linuxdrm_call.
 * Chip register behavior is covered separately by the original encoders. */
#define I2C_CHECK(c) do { if (!(c)) return -__LINE__; } while (0)
static unsigned i2c_probes, i2c_removes, i2c_actions, i2c_probe_new_calls;
static bool i2c_probe_refuse;
static struct i2c_client *i2c_remove_sibling;
static int i2c_cookie;
static void i2c_action(void *p) { if (p == &i2c_cookie) i2c_actions++; }
static int i2c_probe(struct i2c_client *c, const struct i2c_device_id *id)
{
    I2C_CHECK(id && id->driver_data == 42 && c->dev.driver && c->irq == c->init_irq);
    i2c_probes++;
    int ret = devm_add_action(&c->dev, i2c_action, &i2c_cookie);
    if (ret) return ret;
    i2c_set_clientdata(c, &i2c_cookie);
    return i2c_probe_refuse ? -ENXIO : 0;
}
static int i2c_probe_new(struct i2c_client *c)
{ I2C_CHECK(c->dev.driver); i2c_probe_new_calls++; return 0; }
static void i2c_remove(struct i2c_client *c)
{
    if (i2c_get_clientdata(c) == &i2c_cookie && c->dev.driver) i2c_removes++;
    if (i2c_remove_sibling && i2c_remove_sibling!=c) {
        struct i2c_client *other=i2c_remove_sibling;i2c_remove_sibling=NULL;
        i2c_unregister_device(other);
    }
}
static int i2c_xfer(struct i2c_adapter *a, struct i2c_msg *m, int n)
{ (void)a; (void)m; return n; }
static const struct i2c_algorithm i2c_test_algo = {.master_xfer = i2c_xfer};
static const struct i2c_device_id i2c_test_ids[] = {{"ciuki-i2c",42},{}};
static struct i2c_driver i2c_test_driver = {
    .driver.name = "ciuki-i2c", .id_table = i2c_test_ids,
    .probe = i2c_probe, .remove = i2c_remove,
};
int ciuki_kms_i2c_test(void *unused)
{
    (void)unused;
    struct linuxdrm_stats before, after;
    linuxdrm_get_stats(NULL,&before);
    i2c_probes = i2c_removes = i2c_actions = i2c_probe_new_calls = 0;
    i2c_probe_refuse = false;
    i2c_remove_sibling = NULL;
    /* A synthetic module-code interval is inspected, never executed. It
     * proves that a registered driver and a removed-but-referenced client
     * still veto unloading their callback/platform-data owner. */
    const uint32_t low=0x70010000u, high=0x70011000u;
    I2C_CHECK(!linuxdrm_layer_references(low,high));
    i2c_test_driver.shutdown=(void (*)(struct i2c_client *))(uintptr_t)low;
    struct i2c_adapter a = {.name="ciuki-explicit-i2c", .algo=&i2c_test_algo};
    struct i2c_board_info b = {I2C_BOARD_INFO("ciuki-i2c", 0x38), .irq=7, .platform_data=&i2c_cookie};
    I2C_CHECK(PTR_ERR(i2c_new_client_device(&a,&b)) == -ENODEV);
    I2C_CHECK(!i2c_add_adapter(&a) && i2c_add_adapter(&a) == -EBUSY);
    struct i2c_client *c = i2c_new_client_device(&a,&b);
    I2C_CHECK(!IS_ERR(c) && !i2c_client_has_driver(c) && c->dev.platform_data == &i2c_cookie &&
              c->dev.parent == &a.dev && device_is_registered(&c->dev));
    I2C_CHECK(PTR_ERR(i2c_new_client_device(&a,&b)) == -EBUSY);
    I2C_CHECK(!i2c_register_driver(NULL,&i2c_test_driver) && i2c_client_has_driver(c) && i2c_probes == 1);
    I2C_CHECK(linuxdrm_layer_references(low,high)==1);
    I2C_CHECK(i2c_register_driver(NULL,&i2c_test_driver) == -EBUSY);
    struct i2c_driver duplicate = {.driver.name="ciuki-i2c", .id_table=i2c_test_ids};
    I2C_CHECK(i2c_register_driver(NULL,&duplicate) == -EBUSY);
    i2c_del_driver(&i2c_test_driver);
    I2C_CHECK(!i2c_client_has_driver(c) && i2c_removes == 1 && i2c_actions == 1 && !i2c_get_clientdata(c));
    I2C_CHECK(!linuxdrm_layer_references(low,high));
    i2c_del_driver(&i2c_test_driver);
    i2c_probe_refuse = true;
    I2C_CHECK(!i2c_register_driver(NULL,&i2c_test_driver) && !i2c_client_has_driver(c) &&
              i2c_probes == 2 && i2c_actions == 2 && !i2c_get_clientdata(c));
    i2c_del_driver(&i2c_test_driver); i2c_probe_refuse = false;
    I2C_CHECK(!i2c_register_driver(NULL,&i2c_test_driver) && i2c_client_has_driver(c) && i2c_probes == 3);
    get_device(&c->dev);
    c->dev.platform_data=(void *)(uintptr_t)(low+8);
    i2c_unregister_device(c);
    I2C_CHECK(!i2c_client_has_driver(c) && !device_is_registered(&c->dev) && i2c_removes == 2 && i2c_actions == 3);
    I2C_CHECK(linuxdrm_layer_references(low,high)==2);
    put_device(&c->dev);
    I2C_CHECK(linuxdrm_layer_references(low,high)==1);
    i2c_unregister_device(NULL); i2c_unregister_device(ERR_PTR(-ENOMEM));
    /* The driver already exists when the next explicit client appears. */
    c = i2c_new_client_device(&a,&b);
    I2C_CHECK(!IS_ERR(c) && i2c_client_has_driver(c) && i2c_probes == 4);
    struct i2c_board_info ten = b; ten.flags = I2C_M_TEN;
    struct i2c_client *t = i2c_new_client_device(&a,&ten);
    I2C_CHECK(!IS_ERR(t) && i2c_client_has_driver(t) && i2c_probes == 5);
    I2C_CHECK(PTR_ERR(i2c_new_client_device(&a,&ten)) == -EBUSY);
    i2c_unregister_device(t);
    struct i2c_board_info slave=b;slave.flags=I2C_CLIENT_SLAVE;
    t=i2c_new_client_device(&a,&slave);I2C_CHECK(!IS_ERR(t) && i2c_client_has_driver(t));
    I2C_CHECK(PTR_ERR(i2c_new_client_device(&a,&slave))==-EBUSY);i2c_unregister_device(t);
    b.addr=0; I2C_CHECK(PTR_ERR(i2c_new_client_device(&a,&b)) == -EINVAL);
    b.addr=0x80; I2C_CHECK(PTR_ERR(i2c_new_client_device(&a,&b)) == -EINVAL);
    ten.addr=0x400; I2C_CHECK(PTR_ERR(i2c_new_client_device(&a,&ten)) == -EINVAL);
    ten.addr=0; t=i2c_new_client_device(&a,&ten); I2C_CHECK(!IS_ERR(t)); i2c_unregister_device(t);
    ten.addr=0x3ff; t=i2c_new_client_device(&a,&ten); I2C_CHECK(!IS_ERR(t)); i2c_unregister_device(t);
    b.addr=0x39; memset(b.type,'x',sizeof(b.type));
    I2C_CHECK(PTR_ERR(i2c_new_client_device(&a,&b)) == -EINVAL);
    memset(b.type,0,sizeof(b.type)); I2C_CHECK(PTR_ERR(i2c_new_client_device(&a,&b)) == -EINVAL);
    struct i2c_board_info sibling={I2C_BOARD_INFO("ciuki-i2c",0x40)};
    i2c_remove_sibling=i2c_new_client_device(&a,&sibling);I2C_CHECK(!IS_ERR(i2c_remove_sibling));
    i2c_del_driver(&i2c_test_driver);I2C_CHECK(!i2c_remove_sibling && !i2c_client_has_driver(c));
    I2C_CHECK(!i2c_add_driver(&i2c_test_driver) && i2c_client_has_driver(c));
    i2c_del_adapter(&a); i2c_del_adapter(&a);
    I2C_CHECK(i2c_removes == i2c_probes-1 && i2c_actions == i2c_probes);
    i2c_del_driver(&i2c_test_driver);
    /* probe_new wins over probe; a table without a callback stays unbound. */
    I2C_CHECK(!i2c_add_adapter(&a));
    strscpy(b.type,"ciuki-i2c",sizeof(b.type)); b.addr=0x38;
    i2c_test_driver.probe_new=i2c_probe_new;
    I2C_CHECK(!i2c_add_driver(&i2c_test_driver));
    c=i2c_new_client_device(&a,&b);
    I2C_CHECK(!IS_ERR(c) && i2c_client_has_driver(c) && i2c_probe_new_calls == 1);
    i2c_unregister_device(c); i2c_del_driver(&i2c_test_driver);
    i2c_test_driver.probe_new=NULL; i2c_test_driver.probe=NULL;
    I2C_CHECK(!i2c_add_driver(&i2c_test_driver)); c=i2c_new_client_device(&a,&b);
    I2C_CHECK(!IS_ERR(c) && !i2c_client_has_driver(c));
    i2c_del_adapter(&a); i2c_del_driver(&i2c_test_driver); i2c_test_driver.probe=i2c_probe;
    linuxdrm_get_stats(NULL,&after);
    I2C_CHECK(after.i2c_clients==before.i2c_clients &&
              after.i2c_probes==before.i2c_probes+i2c_probes+i2c_probe_new_calls+1 &&
              after.i2c_probe_failures==before.i2c_probe_failures+2);
    I2C_CHECK(!linuxdrm_layer_references(low,high));
    i2c_test_driver.shutdown=NULL;
    return 0;
}
int ciuki_kms_i2c_oom(void *unused)
{
    (void)unused;
    struct i2c_adapter a = {.name="ciuki-i2c-oom", .algo=&i2c_test_algo};
    struct i2c_board_info b = {I2C_BOARD_INFO("missing",0x38)};
    I2C_CHECK(!i2c_add_adapter(&a));
    long ret = PTR_ERR(i2c_new_client_device(&a,&b));
    i2c_del_adapter(&a);
    I2C_CHECK(ret == -ENOMEM);
    return 0;
}
#undef I2C_CHECK
