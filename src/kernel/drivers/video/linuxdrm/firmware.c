/* SPDX-License-Identifier: GPL-2.0-only
 * fx-gpuplat round 3: the firmware loader API of the shared Linux DRM
 * layer (docs/design/gpu-platform-complete.md section 4.9, decision D8).
 *
 * include/linux/firmware.h (v6.1.100, vendored unchanged, CONFIG_FW_LOADER)
 * with the semantics of drivers/base/firmware_loader/main.c:
 * _request_firmware answers -EINVAL for a NULL result pointer or an empty
 * name, sets *firmware_p to NULL on every failure, returns -ENOENT for a
 * missing file; request_firmware_into_buf/request_partial_firmware_into_buf
 * read into the caller's buffer; request_firmware_nowait runs the request
 * as a work item and hands the result (NULL on failure) to the callback;
 * release_firmware(NULL) is a no-op.
 *
 * What replaces the filesystem search (fw_get_filesystem_firmware over
 * fw_path[] = /lib/firmware...): the platform's firmware hook reads the
 * image's read-only copy (D8: C:\WINDOWS\SYSTEM\CIUKI\FIRMWARE\<name>,
 * the FOLDER_ID_FIRMWARE folder) after checking it against the image
 * manifest's SHA-256. Two CiukiOS rules come first: the name must be one
 * the module declared (struct linuxdrm_module.firmware, the list the image
 * build installs), else -ENOENT as for a file the image does not carry;
 * and it must be a plain relative name ([A-Za-z0-9._+-] components
 * separated by '/', no "." or ".." component), else -EINVAL. No user-mode
 * helper, sysfs fallback, firmware cache or compressed variants exist
 * (registration, doc section 3). */
#include "port.h"
#include <linux/firmware.h>

#define LDRM_FIRMWARE_MAX_BYTES (16u << 20)
#define FW_DIRECT 1u     /* request_firmware_direct, firmware_request_nowarn: no warning */

struct ldrm_fw_priv { void *cookie; int into_buf; };

static uint32_t loaded, refused;

void ldrm_firmware_stats(struct linuxdrm_stats *out)
{
    out->firmware_loaded = loaded;
    out->firmware_refused = refused;
}

static bool plain_name(const char *name)
{
    size_t n = strlen(name);
    if (!n || n > 255 || name[0] == '/' || name[n - 1] == '/') return false;
    const char *c = name;
    while (*c) {
        const char *e = c;
        while (*e && *e != '/') e++;
        size_t len = (size_t)(e - c);
        if (!len || (len == 1 && c[0] == '.') || (len == 2 && c[0] == '.' && c[1] == '.')) return false;
        for (const char *q = c; q < e; q++) {
            char ch = *q;
            if (!(isalnum(ch) || ch == '.' || ch == '_' || ch == '-' || ch == '+')) return false;
        }
        c = *e ? e + 1 : e;
    }
    return true;
}

static bool declared(const char *name)
{
    const struct linuxdrm_device *d = ldrm.binding ? ldrm.binding : ldrm.bound;
    if (!d || !d->module->firmware) return false;
    for (const char *const *n = d->module->firmware; *n; n++)
        if (!strcmp(*n, name)) return true;
    return false;
}

static int load(const struct firmware **firmware_p, const char *name, void *buf, size_t size, size_t offset,
                unsigned opt, bool partial)
{
    const struct linuxdrm_platform *p = ldrm.platform;
    struct firmware *fw = NULL;
    int ret;
    if (!firmware_p) return -EINVAL;
    if (!name || name[0] == '\0') { ret = -EINVAL; goto out; }
    if (!plain_name(name)) {
        ldrm_record("[linuxdrm] firmware '%.64s' refused: not a plain relative name", name);
        ret = -EINVAL;
        goto out;
    }
    if (!declared(name)) {
        ldrm_record("[linuxdrm] firmware %s refused: not declared by the module", name);
        ret = -ENOENT;
        goto out;
    }
    if (!p->firmware) { ret = -ENOENT; goto out; }
    fw = ldrm_kmalloc(sizeof(*fw) + sizeof(struct ldrm_fw_priv), GFP_KERNEL | __GFP_ZERO);
    if (!fw) { ret = -ENOMEM; goto out; }
    struct ldrm_fw_priv *priv = (struct ldrm_fw_priv *)(fw + 1);
    fw->priv = priv;
    const void *data = NULL;
    size_t bytes = 0;
    ret = p->firmware(p->ctx, name, &data, &bytes, &priv->cookie);
    if (!ret && (!data || bytes > LDRM_FIRMWARE_MAX_BYTES)) {
        p->firmware_release(p->ctx, priv->cookie);
        priv->cookie = NULL;
        ret = -EFBIG;
    }
    if (ret) {
        if (!(opt & FW_DIRECT))
            ldrm_record("[linuxdrm] Direct firmware load for %s failed with error %d", name, ret);
        goto out;
    }
    if (buf) {
        /* kernel_read_file into the caller's buffer: -EFBIG when a whole
         * file does not fit; a partial read takes what follows offset. */
        size_t want = bytes;
        if (partial) {
            if (offset > bytes) ret = -EINVAL;
            want = offset > bytes ? 0 : min(size, bytes - offset);
        } else if (bytes > size) ret = -EFBIG;
        if (!ret) memcpy(buf, (const u8 *)data + (partial ? offset : 0), want);
        p->firmware_release(p->ctx, priv->cookie);
        priv->cookie = NULL;
        if (ret) goto out;
        priv->into_buf = 1;
        fw->data = buf;
        fw->size = want;
    } else {
        fw->data = data;
        fw->size = bytes;
    }
    loaded++;
out:
    if (ret < 0) {
        refused++;
        if (fw) ldrm_kfree(fw);
        fw = NULL;
    }
    *firmware_p = fw;
    return ret;
}

int request_firmware(const struct firmware **fw, const char *name, struct device *device)
{
    (void)device;
    return load(fw, name, NULL, 0, 0, 0, false);
}

int firmware_request_nowarn(const struct firmware **fw, const char *name, struct device *device)
{
    (void)device;
    return load(fw, name, NULL, 0, 0, FW_DIRECT, false);
}

int firmware_request_platform(const struct firmware **fw, const char *name, struct device *device)
{
    (void)device;   /* no EFI embedded firmware: the image's copy only */
    return load(fw, name, NULL, 0, 0, 0, false);
}

int request_firmware_direct(const struct firmware **fw, const char *name, struct device *device)
{
    (void)device;
    return load(fw, name, NULL, 0, 0, FW_DIRECT, false);
}

int request_firmware_into_buf(const struct firmware **fw, const char *name, struct device *device, void *buf,
                              size_t size)
{
    (void)device;
    if (!buf) return -EINVAL;
    return load(fw, name, buf, size, 0, 0, false);
}

int request_partial_firmware_into_buf(const struct firmware **fw, const char *name, struct device *device,
                                      void *buf, size_t size, size_t offset)
{
    (void)device;
    if (!buf) return -EINVAL;
    return load(fw, name, buf, size, offset, 0, true);
}

void release_firmware(const struct firmware *fw)
{
    if (!fw) return;
    struct ldrm_fw_priv *priv = fw->priv;
    if (priv && priv->cookie && ldrm.platform->firmware_release)
        ldrm.platform->firmware_release(ldrm.platform->ctx, priv->cookie);
    ldrm_kfree(fw);
}

/* Built-in firmware (firmware_request_builtin): none is linked in. */
bool firmware_request_builtin(struct firmware *fw, const char *name)
{
    (void)fw; (void)name;
    return false;
}

struct ldrm_fw_work {
    struct work_struct work;
    const char *name;
    struct device *device;
    void *context;
    void (*cont)(const struct firmware *fw, void *context);
};

static void request_work(struct work_struct *work)
{
    struct ldrm_fw_work *w = container_of(work, struct ldrm_fw_work, work);
    const struct firmware *fw;
    (void)load(&fw, w->name, NULL, 0, 0, 0, false);
    w->cont(fw, w->context);
    put_device(w->device);
    ldrm_kfree(w->name);
    ldrm_kfree(w);
}

int request_firmware_nowait(struct module *module, bool uevent, const char *name, struct device *device, gfp_t gfp,
                            void *context, void (*cont)(const struct firmware *fw, void *context))
{
    (void)module; (void)uevent;
    struct ldrm_fw_work *w = ldrm_kmalloc(sizeof(*w), gfp | __GFP_ZERO);
    if (!w) return -ENOMEM;
    w->name = ldrm_kstrdup(name, gfp);
    if (!w->name) { ldrm_kfree(w); return -ENOMEM; }
    w->device = device;
    w->context = context;
    w->cont = cont;
    get_device(w->device);
    INIT_WORK(&w->work, request_work);
    schedule_work(&w->work);
    return 0;
}
