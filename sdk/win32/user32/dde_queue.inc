/* DDEML queued transactions. Wire records contain bytes and integers only;
 * each peer owns its own HSZ and HDDEDATA. SPDX-License-Identifier:
 * LGPL-2.1-or-later */
#define DQ_WIRE 0x43444447u
#define DQ_WAKE 0x7fffffe0u
#define DQ_REQUEST 1u
#define DQ_REPLY 2u
#define DQ_ADVISE 3u
#define DQ_TERMINATED 4u
#define DQ_ENUM 5u
#define DQ_ENUM_REPLY 6u
#define DQ_CANCEL 7u
#define DQ_ADVACK 8u
#define DQ_LIMIT 64u
struct dq_wire {
  DWORD action, conversation, transaction, type, format, status, bytes, unicode,
      has_data;
  char item[256];
};
struct dq_transaction {
  DWORD id, instance, type, format, user, status;
  uintptr_t conversation, item, data, result;
  BOOL async, done, dispatching, legacy;
  void *payload;
  DWORD bytes;
};
static struct dq_transaction dq_transactions[DQ_LIMIT];
static DWORD dq_serial;
struct dq_pending {
  struct dq_pending *next;
  HWND server, client;
  struct dq_wire wire;
  uint8_t data[];
};
static struct dq_pending *dq_head, *dq_tail;
static UINT dq_count;
static struct {
  DWORD server;
  uintptr_t item;
  UINT format, type;
  BOOL waiting, dirty;
} dq_links[DQ_LIMIT];
static struct {
  DWORD instance;
  uintptr_t handle, members[32];
} dq_lists[16];
static DWORD dq_list_serial;
static UINT dq_find(DWORD id) {
  for (UINT i = 0; i < DQ_LIMIT; i++)
    if (id && dq_transactions[i].id == id)
      return i;
  return DQ_LIMIT;
}
static void dq_release_data(uintptr_t h) {
  UINT d = data_index(h);
  if (d < DATA && !(data_handles[d].flags & 1u))
    DdeFreeDataHandle(h);
}
static BOOL dq_send(HWND target, HWND sender, const struct dq_wire *wire,
                    const void *data) {
  int raw=raw_dq_send(target,sender,wire,data);
  if(raw)return raw>0;
  if (wire->bytes > 65528u - sizeof(*wire))
    return 0;
  uint8_t *p = u32_alloc(sizeof(*wire) + wire->bytes);
  if (!p)
    return 0;
  w32_copy(p, wire, sizeof(*wire));
  if (wire->bytes)
    w32_copy(p + sizeof(*wire), data, wire->bytes);
  COPYDATASTRUCT copy = {DQ_WIRE, sizeof(*wire) + wire->bytes, p};
  if (wire->action != DQ_ENUM && wire->action != DQ_ENUM_REPLY) {
    BOOL sent = u32_send_detached_from(target, &copy, sender);
    u32_free(p);
    return sent;
  }
  uintptr_t result = 0;
  BOOL sent = SendMessageTimeoutA(target, WM_COPYDATA, (WPARAM)sender,
                                  (LPARAM)&copy, 0, 30000, &result);
  u32_free(p);
  return sent && result;
}
static BOOL dq_blocked(DWORD id, uintptr_t conversation) {
  UINT i = instance_of(id), k = conv_index(conversation),
       s = server_conv(conversation);
  if (i == INSTANCES)
    return 1;
  int state = k < 32   ? conversations[k].blocked
              : s < 32 ? incoming[s].blocked
                       : 0;
  return state > 0 || (state == 0 && instances[i].blocked);
}
static void dq_drop(UINT n) {
  struct dq_transaction *t = &dq_transactions[n];
  if (t->data)
    DdeFreeDataHandle(t->data);
  u32_free(t->payload);
  if (valid_string(t->item))
    strings[t->item - 0xc000u].refs--;
  w32_fill(t, 0, sizeof(*t));
}
static void dq_complete(UINT n) {
  struct dq_transaction *t = &dq_transactions[n];
  UINT i = instance_of(t->instance), k = conv_index(t->conversation);
  if (i == INSTANCES || k == 32) {
    dq_drop(n);
    return;
  }
  if (!t->async || !t->done || t->dispatching ||
      dq_blocked(t->instance, t->conversation))
    return;
  t->dispatching = 1;
  DWORD serial_id = t->id;
  if (instances[i].callback)
    dde_callback(i, 0x8080u, t->format, (void *)t->conversation,
                 conversations[k].topic_hsz, t->item, (void *)t->result, t->id,
                 t->status);
  if (t->id == serial_id)
    dq_drop(n);
}
static void dq_terminated(HWND client, HWND server, DWORD conversation) {
  struct dq_wire wire = {.action = DQ_TERMINATED, .conversation = conversation};
  dq_send(client, server, &wire, 0);
}
static LRESULT W32API queue_client(HWND h, UINT message, WPARAM wp, LPARAM lp) {
  U32_GUARD;
  LRESULT raw_result;
  if(raw_ml_client(h,message,wp,lp,&raw_result))return raw_result;
  if (message == DQ_WAKE) {
    if (!wp) {
      for (UINT i = 0; i < INSTANCES; i++)
        if (instances[i].id && instances[i].client == h)
          dq_drain(instances[i].id, 0, 0);
      return 0;
    }
    UINT n = dq_find((DWORD)wp);
    if (n < DQ_LIMIT) {
      struct dq_transaction *t = &dq_transactions[n];
      UINT i = instance_of(t->instance);
      if (i < INSTANCES && instances[i].client == h) {
        if (t->legacy && !t->done) {
          t->result =
              legacy_transaction(t->payload, t->bytes, t->conversation, t->item,
                                 t->format, t->type, 30000, &t->status);
          if (t->type == 0x20b0)
            t->data = t->result;
          t->done = 1;
        }
        dq_complete(n);
      }
    }
    return 0;
  }
  if (message != WM_COPYDATA)
    return DefWindowProcA(h, message, wp, lp);
  const COPYDATASTRUCT *copy = (void *)lp;
  if (!copy || copy->dwData != DQ_WIRE || !copy->lpData ||
      copy->cbData < sizeof(struct dq_wire))
    return 0;
  struct dq_wire w;
  w32_copy(&w, copy->lpData, sizeof(w));
  if (w.bytes != copy->cbData - sizeof(w) || w.bytes > W32R_DATA - sizeof(w) ||
      w.item[255])
    return 0;
  if (w.action == DQ_ENUM_REPLY) {
    for (UINT i = 0; i < INSTANCES; i++)
      if (instances[i].id && instances[i].client == h &&
          instances[i].enumeration_peer == (HWND)wp) {
        if (instances[i].enumeration)
          DdeFreeDataHandle(instances[i].enumeration);
        instances[i].enumeration = DdeCreateDataHandle(
            instances[i].id, (uint8_t *)copy->lpData + sizeof(w), w.bytes, 0, 0,
            0, 0);
        return instances[i].enumeration != 0;
      }
    return 0;
  }
  UINT k = 0;
  while (k < 32 &&
         (!conversations[k].handle || conversations[k].id != w.conversation ||
          conversations[k].server != (HWND)wp ||
          instance_of(conversations[k].instance) == INSTANCES ||
          instances[instance_of(conversations[k].instance)].client != h))
    k++;
  if (k == 32)
    return 0;
  UINT i = instance_of(conversations[k].instance);
  if (i == INSTANCES || instances[i].tid != u32_tid())
    return 0;
  if (w.action == DQ_TERMINATED) {
    if (!conversations[k].terminated) {
      conversations[k].terminated = 1;
      if (instances[i].callback && !(instances[i].flags & 0x200000u))
        dde_callback(i, 0x80c2u, 0, (void *)conversations[k].handle,
                     conversations[k].topic_hsz, 0, 0, 0, 0);
    }
    return 1;
  }
  if (w.action == DQ_REPLY) {
    UINT n = dq_find(w.transaction);
    if (n == DQ_LIMIT)
      return 0;
    struct dq_transaction *t = &dq_transactions[n];
    if (t->conversation != conversations[k].handle || t->done)
      return 0;
    t->status = w.status;
    if (w.has_data) {
      t->data = DdeCreateDataHandle(t->instance,
                                    (const uint8_t *)copy->lpData + sizeof(w),
                                    w.bytes, 0, t->item, t->format, 0);
      t->result = t->data;
    } else
      t->result = t->type == 0x20b0 ? 0 : (w.status & 0x8000u) != 0;
    t->done = 1;
    if (t->async)
      PostMessageA(h, DQ_WAKE, t->id, 0);
    return 1;
  }
  if (w.action == DQ_ADVISE) {
    struct dq_pending *p = u32_alloc(sizeof(*p) + w.bytes);
    if (!p || dq_count == DQ_LIMIT) {
      u32_free(p);
      return 0;
    }
    p->server = (HWND)wp;
    p->client = h;
    p->wire = w;
    p->next = 0;
    if (w.bytes)
      w32_copy(p->data, (uint8_t *)copy->lpData + sizeof(w), w.bytes);
    if (dq_tail)
      dq_tail->next = p;
    else
      dq_head = p;
    dq_tail = p;
    dq_count++;
    PostMessageA(h, DQ_WAKE, 0, 0);
    return 1;
  }
  return 0;
}
static void dq_process(struct dq_pending *p) {
  struct dq_wire *w = &p->wire;
  if (w->status && (int32_t)(u32_ticks() - w->status) >= 0) {
    w->action = 0;
    return;
  }
  UINT s = 0;
  while (s < 32 &&
         (!incoming[s].id || incoming[s].id != w->conversation ||
          incoming[s].window != p->server || incoming[s].client != p->client))
    s++;
  if (s == 32)
    return;
  UINT i = instance_of(incoming[s].instance);
  if (i == INSTANCES)
    return;
  uintptr_t item = w->item[0] ? create_string(instances[i].id, w->item) : 0;
  uintptr_t data = 0, answer = 0;
  UINT base = w->type & ~0xcu;
  uintptr_t conv = 0x60000000u + incoming[s].id;
  DWORD instance = instances[i].id, server_id = incoming[s].id;
  if (w->bytes) {
    if (base == 0x4050 && w->unicode != (DWORD)instances[i].unicode) {
      void *converted = u32_alloc(w->bytes * 2 + 2);
      if (converted) {
        DWORD size = instances[i].unicode
                         ? (u32_to_wide(converted, w->bytes + 1,
                                        (const char *)p->data, -1) +
                            1) *
                               2
                         : u32_to_ansi(converted, w->bytes * 2 + 2,
                                       (const WCHAR *)p->data, -1) +
                               1;
        data = DdeCreateDataHandle(instances[i].id, converted, size, 0, item,
                                   w->format, 0);
        u32_free(converted);
      }
    } else
      data = DdeCreateDataHandle(instances[i].id, p->data, w->bytes, 0, item,
                                 w->format, 0);
  }
  DWORD filter = base == 0x4050   ? 0x8000u
                 : base == 0x20b0 ? 0x10000u
                 : base == 0x1030 ? 0x1000u
                                  : 0;
  if (!(instances[i].flags & filter) && instances[i].callback)
    answer =
        (uintptr_t)dde_callback(i, w->type, w->format, (void *)conv,
                                incoming[s].topic, item, (void *)data, 0, 0);
  if (data)
    DdeFreeDataHandle(data);
  if (instances[i].id != instance || incoming[s].id != server_id) {
    if (valid_string(item))
      strings[item - 0xc000u].refs--;
    p->wire.action = 0;
    return;
  }
  if ((answer == (uintptr_t)-1 || answer == 0xffffffffu)) {
    incoming[s].blocked = 1;
    if (valid_string(item))
      strings[item - 0xc000u].refs--;
    return; /* caller retains/replays this queue entry */
  }
  struct dq_wire reply = *w;
  reply.action = DQ_REPLY;
  reply.bytes = 0;
  reply.status = 0;
  reply.has_data = 0;
  const void *bytes = 0;
  if (base == 0x20b0) {
    UINT d = data_index(answer);
    if (d < DATA) {
      reply.has_data = 1;
      reply.bytes = data_handles[d].size;
      bytes = data_handles[d].data;
      reply.status = 0x8000;
    }
  } else if (base == 0x1030) {
    if (answer)
      for (UINT j = 0; j < DQ_LIMIT; j++)
        if (!dq_links[j].server ||
            (dq_links[j].server == incoming[s].id && dq_links[j].item == item &&
             dq_links[j].format == w->format)) {
          if (!dq_links[j].server) {
            dq_links[j].item = item;
            if (valid_string(item))
              strings[item - 0xc000u].refs++;
          }
          dq_links[j].server = incoming[s].id;
          dq_links[j].format = w->format;
          dq_links[j].type = w->type;
          reply.status = 0x8000;
          break;
        }
  } else if (base == 0x8040) {
    for (UINT j = 0; j < DQ_LIMIT; j++)
      if (dq_links[j].server == incoming[s].id &&
          (!item || dq_links[j].item == item) &&
          (!w->format || dq_links[j].format == w->format)) {
        if (valid_string(dq_links[j].item))
          strings[dq_links[j].item - 0xc000u].refs--;
        w32_fill(&dq_links[j], 0, sizeof(dq_links[j]));
      }
    reply.status = 0x8000;
  } else
    reply.status = (DWORD)answer & 0xc000u;
  dq_send(p->client, p->server, &reply, bytes);
  if (base == 0x20b0 && data_index(answer) < DATA)
    dq_release_data(answer);
  if (valid_string(item))
    strings[item - 0xc000u].refs--;
  /* Mark processed independently of the acknowledgement, which may be 0. */
  p->wire.action = 0;
}
static void dq_drain(DWORD id, uintptr_t conversation, BOOL one) {
  for (;;) {
    struct dq_pending **at = &dq_head, *p = 0;
    DWORD owner = 0;
    uintptr_t conv = 0;
    while (*at) {
      p = *at;
      owner = 0;
      conv = 0;
      if (p->wire.action == DQ_REQUEST) {
        for (UINT s = 0; s < 32; s++)
          if (incoming[s].id == p->wire.conversation &&
              incoming[s].window == p->server) {
            owner = incoming[s].instance;
            conv = 0x60000000u + incoming[s].id;
            break;
          }
      } else {
        for (UINT k = 0; k < 32; k++)
          if (conversations[k].handle &&
              conversations[k].id == p->wire.conversation &&
              conversations[k].server == p->server) {
            owner = conversations[k].instance;
            conv = conversations[k].handle;
            break;
          }
      }
      if (owner == id && (!conversation || conversation == conv) &&
          !dq_blocked(owner, conv))
        break;
      at = &p->next;
    }
    if (!*at)
      break;
    /* No queue pointer survives an application callback. */
    *at = p->next;
    dq_count--;
    dq_tail = dq_head;
    while (dq_tail && dq_tail->next)
      dq_tail = dq_tail->next;
    if (p->wire.action == DQ_REQUEST)
      dq_process(p);
    else {
      UINT i = instance_of(owner), k = conv_index(conv);
      uintptr_t item = create_string(owner, p->wire.item), data = 0, answer = 0;
      if (p->wire.has_data)
        data = DdeCreateDataHandle(owner, p->data, p->wire.bytes, 0, item,
                                   p->wire.format, 0);
      if (i < INSTANCES && k < 32 && instances[i].callback)
        answer = (uintptr_t)dde_callback(
            i, 0x4010u | (p->wire.type & 8u), p->wire.format, (void *)conv,
            conversations[k].topic_hsz, item, (void *)data, 0, 0);
      if (data)
        DdeFreeDataHandle(data);
      if (valid_string(item))
        strings[item - 0xc000u].refs--;
      if ((answer == (uintptr_t)-1 || answer == 0xffffffffu) && k < 32 &&
          conversations[k].handle == conv)
        conversations[k].blocked = 1;
      else {
        if (p->wire.type & 8u) {
          struct dq_wire ack = p->wire;
          ack.action = DQ_ADVACK;
          ack.bytes = 0;
          ack.has_data = 0;
          ack.status = (DWORD)answer & 0xc000u;
          dq_send(p->server, p->client, &ack, 0);
        }
        p->wire.action = 0;
      }
    }
    if (p->wire.action && instance_of(owner) < INSTANCES &&
        (conv_index(conv) < 32 || server_conv(conv) < 32)) {
      p->next = dq_head;
      dq_head = p;
      dq_count++;
      if (!dq_tail)
        dq_tail = p;
    } else
      u32_free(p);
    if (one)
      break;
  }
}
static BOOL queue_server(HWND h, WPARAM wp, LPARAM lp, LRESULT *result) {
  const COPYDATASTRUCT *copy = (void *)lp;
  if (!copy || copy->dwData != DQ_WIRE)
    return 0;
  *result = 0;
  if (!copy->lpData || copy->cbData < sizeof(struct dq_wire))
    return 1;
  struct dq_wire w;
  w32_copy(&w, copy->lpData, sizeof(w));
  if (w.action == DQ_ENUM && !w.bytes && copy->cbData == sizeof(w)) {
    UINT i = 0, n = 0;
    while (i < INSTANCES) {
      for (n = 0; n < NAMES; n++)
        if (instances[i].windows[n] == h)
          break;
      if (n < NAMES)
        break;
      i++;
    }
    if (i == INSTANCES || instances[i].tid != u32_tid() || !IsWindow((HWND)wp))
      return 1;
    uintptr_t pairs =
        instances[i].callback
            ? (uintptr_t)dde_callback(i, 0x20e2u, 0, 0, 0,
                                      instances[i].names[n], 0, 0, 0)
            : 0;
    UINT d = data_index(pairs);
    if (d == DATA)
      return 1;
    char *names = u32_alloc(32 * 512);
    DWORD count = 0;
    if (names)
      for (DWORD at = 0;
           at + 2 * sizeof(uintptr_t) <= data_handles[d].size && count < 32;
           at += 2 * sizeof(uintptr_t)) {
        uintptr_t service, topic;
        w32_copy(&service, data_handles[d].data + at, sizeof(service));
        w32_copy(&topic, data_handles[d].data + at + sizeof(service),
                 sizeof(topic));
        if (!service && !topic)
          break;
        if (!valid_string(service) || !valid_string(topic))
          continue;
        u32_strcpy(names + count * 512, 256, strings[service - 0xc000u].text);
        u32_strcpy(names + count * 512 + 256, 256,
                   strings[topic - 0xc000u].text);
        count++;
      }
    struct dq_wire reply = {.action = DQ_ENUM_REPLY, .bytes = count * 512};
    *result = names && dq_send((HWND)wp, h, &reply, names);
    u32_free(names);
    dq_release_data(pairs);
    return 1;
  }
  if (w.action == DQ_ADVACK && !w.bytes && !w.item[255] &&
      copy->cbData == sizeof(w)) {
    UINT n = 0;
    while (n < 32 &&
           (!incoming[n].id || incoming[n].id != w.conversation ||
            incoming[n].window != h || incoming[n].client != (HWND)wp))
      n++;
    if (n == 32)
      return 1;
    UINT i = instance_of(incoming[n].instance);
    if (i == INSTANCES || instances[i].tid != u32_tid())
      return 1;
    uintptr_t item = create_string(instances[i].id, w.item);
    BOOL changed = 0;
    for (UINT j = 0; j < DQ_LIMIT; j++)
      if (dq_links[j].server == incoming[n].id && dq_links[j].item == item &&
          dq_links[j].format == w.format) {
        dq_links[j].waiting = 0;
        changed = dq_links[j].dirty;
        dq_links[j].dirty = 0;
        break;
      }
    if (changed)
      queue_advise(instances[i].id, incoming[n].topic, item);
    if (valid_string(item))
      strings[item - 0xc000u].refs--;
    *result = 1;
    return 1;
  }
  if (w.action == DQ_CANCEL && !w.bytes && copy->cbData == sizeof(w)) {
    struct dq_pending **at = &dq_head;
    while (*at) {
      struct dq_pending *p = *at;
      if (p->server == h && p->client == (HWND)wp &&
          p->wire.conversation == w.conversation &&
          p->wire.transaction == w.transaction) {
        *at = p->next;
        u32_free(p);
        dq_count--;
      } else
        at = &p->next;
    }
    dq_tail = dq_head;
    while (dq_tail && dq_tail->next)
      dq_tail = dq_tail->next;
    *result = 1;
    return 1;
  }
  if (w.action != DQ_REQUEST || w.bytes != copy->cbData - sizeof(w) ||
      w.bytes > W32R_DATA - sizeof(w) || w.item[255])
    return 1;
  UINT base = w.type & ~0xcu;
  if (base != 0x4050u && base != 0x20b0u && base != 0x1030u && base != 0x8040u)
    return 1;
  if (base == 0x4050u) {
    const uint8_t *text = (uint8_t *)copy->lpData + sizeof(w);
    if (!w.bytes || w.unicode > 1 || text[w.bytes - 1] ||
        (w.unicode && (w.bytes < 2 || w.bytes % 2 || text[w.bytes - 2])))
      return 1;
  } else if (w.bytes || (base != 0x8040u && (!w.item[0] || !w.format)))
    return 1;
  UINT s = 0;
  while (s < 32 && (!incoming[s].id || incoming[s].id != w.conversation ||
                    incoming[s].window != h || incoming[s].client != (HWND)wp))
    s++;
  if (s == 32 || instance_of(incoming[s].instance) == INSTANCES ||
      instances[instance_of(incoming[s].instance)].tid != u32_tid())
    return 1;
  struct dq_pending *p = u32_alloc(sizeof(*p) + w.bytes);
  if (!p || dq_count == DQ_LIMIT) {
    u32_free(p);
    return 1;
  }
  p->server = h;
  p->client = (HWND)wp;
  p->wire = w;
  p->next = 0;
  if (w.bytes)
    w32_copy(p->data, (uint8_t *)copy->lpData + sizeof(w), w.bytes);
  if (dq_tail)
    dq_tail->next = p;
  else
    dq_head = p;
  dq_tail = p;
  dq_count++;
  dq_drain(incoming[s].instance, 0, 0);
  *result = 1;
  return 1;
}
static uintptr_t queue_transaction(void *data, DWORD bytes,
                                   uintptr_t conversation, uintptr_t item,
                                   UINT format, UINT type, DWORD timeout,
                                   DWORD *result) {
  if (result)
    *result = 0;
  UINT k = conv_index(conversation);
  if (k == 32)
    return 0;
  UINT i = instance_of(conversations[k].instance);
  if (i == INSTANCES)
    return 0;
  if (instances[i].tid != u32_tid() || !timeout ||
      (item && !valid_string(item)))
    return fail(i, DMLERR_INVALIDPARAMETER);
  if (u32_thread()->dde_active)
    return fail(i, DMLERR_REENTRANCY);
  UINT base = type & ~0xcu;
  if (base != 0x4050u && base != 0x20b0u && base != 0x1030u && base != 0x8040u)
    return fail(i, DMLERR_INVALIDPARAMETER);
  BOOL legacy = !conversations[k].server || conversations[k].raw==1;
  if (legacy && timeout != 0xffffffffu)
    return legacy_transaction(data, bytes, conversation, item, format, type,
                              timeout, result);
  if (conversations[k].terminated)
    return fail(i, DMLERR_NO_CONV_ESTABLISHED);
  if (base == 0x4050 ? item || !data : base != 0x8040 && (!item || !format))
    return fail(i, DMLERR_INVALIDPARAMETER);
  UINT n = 0;
  while (n < DQ_LIMIT && dq_transactions[n].id)
    n++;
  if (n == DQ_LIMIT || dq_serial == 0xffffffffu)
    return fail(i, DMLERR_MEMORY_ERROR);
  struct dq_wire w = {.action = DQ_REQUEST,
                      .conversation = conversations[k].id,
                      .transaction = ++dq_serial,
                      .type = type,
                      .format = format,
                      .unicode = instances[i].unicode};
  w.status = timeout == 0xffffffffu ? 0 : u32_ticks() + timeout;
  const void *payload = data;
  if (base == 0x4050) {
    if (bytes == 0xffffffffu) {
      UINT d = data_index((uintptr_t)data);
      if (d == DATA)
        return fail(i, DMLERR_INVALIDPARAMETER);
      payload = data_handles[d].data;
      bytes = data_handles[d].size;
    }
    if (!bytes || bytes > W32R_DATA - sizeof(w))
      return fail(i, DMLERR_INVALIDPARAMETER);
    const uint8_t *text = payload;
    if (text[bytes - 1] ||
        (instances[i].unicode && (bytes < 2 || bytes % 2 || text[bytes - 2])))
      return fail(i, DMLERR_INVALIDPARAMETER);
    w.bytes = bytes;
  }
  if (item)
    u32_strcpy(w.item, sizeof(w.item), strings[item - 0xc000u].text);
  struct dq_transaction *t = &dq_transactions[n];
  *t = (struct dq_transaction){.id = w.transaction,
                               .instance = instances[i].id,
                               .conversation = conversation,
                               .item = item,
                               .type = type,
                               .format = format,
                               .async = timeout == 0xffffffffu};
  if (item)
    strings[item - 0xc000u].refs++;
  if (legacy) {
    t->legacy = 1;
    t->bytes = w.bytes;
    if (w.bytes) {
      t->payload = u32_alloc(w.bytes);
      if (!t->payload) {
        dq_drop(n);
        return fail(i, DMLERR_MEMORY_ERROR);
      }
      w32_copy(t->payload, payload, w.bytes);
    }
    if (!PostMessageA(instances[i].client, DQ_WAKE, t->id, 0)) {
      dq_drop(n);
      return fail(i, DMLERR_SYS_ERROR);
    }
    if (result)
      *result = t->id;
    return 1;
  }
  BOOL sent =
      dq_send(conversations[k].server, instances[i].client, &w, payload);
  if (!sent) {
    dq_drop(n);
    return fail(i, DMLERR_SYS_ERROR);
  }
  if (t->async) {
    if (result)
      *result = t->id;
    return 1;
  }
  DWORD start = u32_ticks();
  u32_thread()->dde_active = 1;
  while (!t->done && t->id && u32_ticks() - start < timeout) {
    MSG m;
    if (PeekMessageA(&m, 0, 0, 0, 0) && m.message != 0x12 &&
        PeekMessageA(&m, 0, 0, 0, 1))
      DispatchMessageA(&m);
    if (!t->done) {
      UINT saved = u32_suspend();
      u32_backend.pause(1);
      u32_resume(saved);
    }
  }
  u32_thread()->dde_active = 0;
  BOOL finished = t->done;
  if (!finished) {
    struct dq_wire cancel = {.action = DQ_CANCEL,
                             .conversation = conversations[k].id,
                             .transaction = t->id};
    dq_send(conversations[k].server, instances[i].client, &cancel, 0);
  }
  uintptr_t answer = finished ? t->result : 0;
  DWORD status = t->status;
  if (result)
    *result = status;
  t->data = 0;
  dq_drop(n);
  if (!answer)
    fail(i, !finished         ? base == 0x4050   ? DMLERR_EXECACKTIMEOUT
                                : base == 0x1030 ? 0x4000u
                                : base == 0x8040 ? 0x4010u
                                                 : DMLERR_DATAACKTIMEOUT
            : status & 0x4000 ? 0x4001
                              : 0x4009);
  return answer;
}
static BOOL queue_enable(DWORD id, uintptr_t conversation, UINT command) {
  UINT i = instance_of(id), k = conv_index(conversation),
       s = server_conv(conversation);
  if (i == INSTANCES || instances[i].tid != u32_tid())
    return 0;
  if (command != 0 && command != 0x80 && command != 8 && command != 2)
    return fail(i, DMLERR_INVALIDPARAMETER);
  if (conversation && (k == 32 || conversations[k].instance != id) &&
      (s == 32 || incoming[s].instance != id))
    return fail(i, DMLERR_INVALIDPARAMETER);
  if (command == 2) {
    for (UINT n = 0; n < DQ_LIMIT; n++)
      if (dq_transactions[n].instance == id && dq_transactions[n].done &&
          !dq_transactions[n].dispatching &&
          (!conversation || dq_transactions[n].conversation == conversation))
        return 1;
    for (struct dq_pending *p = dq_head; p; p = p->next) {
      for (UINT n = 0; n < 32; n++)
        if (incoming[n].id == p->wire.conversation &&
            incoming[n].instance == id &&
            (!conversation || conversation == 0x60000000u + incoming[n].id))
          return 1;
      for (UINT n = 0; n < 32; n++)
        if (conversations[n].handle &&
            conversations[n].id == p->wire.conversation &&
            conversations[n].instance == id &&
            (!conversation || conversation == conversations[n].handle))
          return 1;
    }
    return 0;
  }
  if (conversation) {
    if (k < 32)
      conversations[k].blocked = command == 8 ? 1 : -1;
    else
      incoming[s].blocked = command == 8 ? 1 : -1;
  } else {
    instances[i].blocked = command == 8;
    for (UINT n = 0; n < 32; n++) {
      if (conversations[n].instance == id)
        conversations[n].blocked = 0;
      if (incoming[n].instance == id)
        incoming[n].blocked = 0;
    }
  }
  if (command != 8) {
    BOOL one = command == 0x80;
    for (UINT n = 0; n < DQ_LIMIT; n++)
      if (dq_transactions[n].instance == id && dq_transactions[n].async &&
          dq_transactions[n].done &&
          (!conversation || dq_transactions[n].conversation == conversation)) {
        dq_complete(n);
        if (one)
          goto disable;
      }
    dq_drain(id, conversation, one);
    if (one) {
    disable:
      if (conversation) {
        if (k < 32)
          conversations[k].blocked = 1;
        else
          incoming[s].blocked = 1;
      } else
        instances[i].blocked = 1;
    }
  }
  return 1;
}
static BOOL queue_user(uintptr_t conversation, DWORD transaction, DWORD user,
                       BOOL set, DWORD *out) {
  UINT n = dq_find(transaction);
  if (n == DQ_LIMIT || dq_transactions[n].conversation != conversation) {
    UINT k = conv_index(conversation), s = server_conv(conversation);
    return fail(instance_of(k < 32   ? conversations[k].instance
                            : s < 32 ? incoming[s].instance
                                     : 0),
                DMLERR_UNFOUND_QUEUE_ID);
  }
  if (set)
    dq_transactions[n].user = user;
  if (out)
    *out = dq_transactions[n].user;
  return 1;
}
static BOOL queue_abandon(DWORD id, uintptr_t conversation, DWORD transaction) {
  if (instance_of(id) == INSTANCES)
    return 0;
  for (UINT n = 0; n < DQ_LIMIT; n++)
    if (dq_transactions[n].instance == id &&
        (!conversation || dq_transactions[n].conversation == conversation) &&
        (!transaction || dq_transactions[n].id == transaction)) {
      UINT k = conv_index(dq_transactions[n].conversation), i = instance_of(id);
      if (k < 32 && i < INSTANCES && !dq_transactions[n].legacy &&
          !dq_transactions[n].done) {
        struct dq_wire cancel = {.action = DQ_CANCEL,
                                 .conversation = conversations[k].id,
                                 .transaction = dq_transactions[n].id};
        dq_send(conversations[k].server, instances[i].client, &cancel, 0);
      }
      dq_drop(n);
    }
  return 1;
}
static void dq_server_cleanup(DWORD server) {
  for (UINT j = 0; j < DQ_LIMIT; j++)
    if (dq_links[j].server == server) {
      if (valid_string(dq_links[j].item))
        strings[dq_links[j].item - 0xc000u].refs--;
      w32_fill(&dq_links[j], 0, sizeof(dq_links[j]));
    }
  struct dq_pending **at = &dq_head;
  while (*at) {
    struct dq_pending *p = *at;
    if (p->wire.conversation == server) {
      *at = p->next;
      u32_free(p);
      dq_count--;
    } else
      at = &p->next;
  }
  dq_tail = dq_head;
  while (dq_tail && dq_tail->next)
    dq_tail = dq_tail->next;
}
static void queue_cleanup(DWORD id, uintptr_t conversation) {
  queue_abandon(id, conversation, 0);
  UINT k = conv_index(conversation);
  if (k < 32) {
    struct dq_pending **at = &dq_head;
    while (*at) {
      struct dq_pending *p = *at;
      if (p->wire.conversation == conversations[k].id &&
          p->server == conversations[k].server) {
        *at = p->next;
        u32_free(p);
        dq_count--;
      } else
        at = &p->next;
    }
    dq_tail = dq_head;
    while (dq_tail && dq_tail->next)
      dq_tail = dq_tail->next;
  }
  if (!conversation)
    for (UINT n = 0; n < 16; n++)
      if (dq_lists[n].instance == id)
        w32_fill(&dq_lists[n], 0, sizeof(dq_lists[n]));
}
static BOOL queue_advise(DWORD id, uintptr_t topic, uintptr_t item) {
  UINT i = instance_of(id);
  if (i == INSTANCES || !valid_string(item) || (topic && !valid_string(topic)))
    return 0;
  for (UINT j = 0; j < DQ_LIMIT; j++)
    if (dq_links[j].server && dq_links[j].item == item) {
      UINT s = 0;
      while (s < 32 && (incoming[s].id != dq_links[j].server ||
                        incoming[s].instance != id))
        s++;
      if (s == 32 || (topic && incoming[s].topic != topic))
        continue;
      if (dq_links[j].waiting) {
        dq_links[j].dirty = 1;
        continue;
      }
      DWORD server_id = incoming[s].id;
      struct dq_wire w = {.action = DQ_ADVISE,
                          .conversation = server_id,
                          .format = dq_links[j].format,
                          .type = dq_links[j].type & 8u};
      u32_strcpy(w.item, sizeof(w.item), strings[item - 0xc000u].text);
      uintptr_t data = 0;
      const void *bytes = 0;
      if (!(dq_links[j].type & 4) && instances[i].callback) {
        data = (uintptr_t)dde_callback(
            i, 0x2022u, w.format,
            (void *)(uintptr_t)(0x60000000u + incoming[s].id),
            incoming[s].topic, item, 0, 1, 0);
        UINT d = data_index(data);
        if (d == DATA)
          continue;
        w.has_data = 1;
        w.bytes = data_handles[d].size;
        bytes = data_handles[d].data;
      }
      if (dq_links[j].server == server_id && incoming[s].id == server_id) {
        dq_links[j].waiting = (w.type & 8u) != 0;
        if (!dq_send(incoming[s].client, incoming[s].window, &w, bytes))
          dq_links[j].waiting = 0;
      }
      if (data)
        dq_release_data(data);
    }
  return 1;
}
struct dq_search {
  DWORD id;
  uintptr_t service, topic, list;
  void *context;
  UINT index;
};
static BOOL W32API dq_list_window(HWND h, LPARAM param) {
  struct dq_search *s = (void *)param;
  char cls[64], name[256];
  if (!GetClassNameA(h, cls, sizeof(cls)) || w32_stricmp(cls, CIUKI_DDE_CLASS))
    return 1;
  if (!GetWindowTextA(h, name, sizeof(name)))
    return 1;
  uintptr_t service = create_string(s->id, name);
  if (!service)
    return 0;
  if (s->service && service != s->service) {
    DdeFreeStringHandle(s->id, service);
    return 1;
  }
  for (UINT n = 0; n < 32; n++) {
    UINT k = conv_index(dq_lists[s->index].members[n]);
    if (s->topic && k < 32 && conversations[k].server == h &&
        conversations[k].topic_hsz == s->topic) {
      DdeFreeStringHandle(s->id, service);
      return 1;
    }
  }
  if (!s->topic) {
    UINT i = instance_of(s->id);
    if (!instances[i].client) {
      WNDCLASSA cls = {.lpfnWndProc = queue_client,
                       .lpszClassName = "Ciuki DDEML client"};
      RegisterClassA(&cls);
      instances[i].client = CreateWindowExA(
          0, cls.lpszClassName, "", 0x80000000u, 0, 0, 1, 1, 0, 0, 0, 0);
    }
    instances[i].enumeration_peer = h;
    struct dq_wire request = {.action = DQ_ENUM};
    dq_send(h, instances[i].client, &request, 0);
    instances[i].enumeration_peer = 0;
    UINT d = data_index(instances[i].enumeration);
    if (d < DATA) {
      DWORD size = data_handles[d].size;
      uint8_t *pairs = u32_alloc(size);
      if (pairs)
        w32_copy(pairs, data_handles[d].data, size);
      DdeFreeDataHandle(instances[i].enumeration);
      instances[i].enumeration = 0;
      for (DWORD at = 0; pairs && at + 512 <= size; at += 512) {
        if (pairs[at + 255] || pairs[at + 511])
          continue;
        uintptr_t topic = create_string(s->id, (char *)pairs + at + 256);
        if (topic) {
          struct dq_search child = *s;
          child.topic = topic;
          dq_list_window(h, (LPARAM)&child);
          DdeFreeStringHandle(s->id, topic);
        }
      }
      u32_free(pairs);
    }
    DdeFreeStringHandle(s->id, service);
    return 1;
  }
  uintptr_t conv = connect_server(s->id, service, s->topic, s->context, h);
  DdeFreeStringHandle(s->id, service);
  if (conv)
    for (UINT n = 0; n < 32; n++)
      if (!dq_lists[s->index].members[n]) {
        dq_lists[s->index].members[n] = conv;
        return 1;
      }
  if (conv)
    DdeDisconnect(conv);
  return 1;
}
uintptr_t W32API DdeConnectList(DWORD id, uintptr_t service, uintptr_t topic,
                                uintptr_t old, void *context) {
  U32_GUARD;
  UINT i = instance_of(id), n = 0;
  if (i == INSTANCES || (service && !valid_string(service)) ||
      (topic && !valid_string(topic)))
    return 0;
  if (old) {
    while (n < 16 && dq_lists[n].handle != old)
      n++;
    if (n == 16 || dq_lists[n].instance != id)
      return fail(i, DMLERR_INVALIDPARAMETER);
  } else {
    while (n < 16 && dq_lists[n].handle)
      n++;
    if (n == 16)
      return fail(i, DMLERR_MEMORY_ERROR);
    dq_lists[n].instance = id;
  }
  dq_lists[n].handle = 0x70000000u + (++dq_list_serial);
  for (UINT j = 0; j < 32; j++)
    if (conv_index(dq_lists[n].members[j]) == 32)
      dq_lists[n].members[j] = 0;
  struct dq_search search = {id,      service, topic, dq_lists[n].handle,
                             context, n};
  EnumWindows(dq_list_window, (LPARAM)&search);
  return dq_lists[n].handle;
}
uintptr_t W32API DdeQueryNextServer(uintptr_t list, uintptr_t previous) {
  U32_GUARD;
  UINT n = 0;
  while (n < 16 && dq_lists[n].handle != list)
    n++;
  if (n == 16 || !list)
    return 0;
  BOOL found = !previous;
  for (UINT j = 0; j < 32; j++) {
    uintptr_t h = dq_lists[n].members[j];
    if (found && conv_index(h) < 32 &&
        !conversations[conv_index(h)].terminated &&
        (!conversations[conv_index(h)].server ||
         IsWindow(conversations[conv_index(h)].server)))
      return h;
    if (h == previous)
      found = 1;
  }
  return 0;
}
BOOL W32API DdeDisconnectList(uintptr_t list) {
  U32_GUARD;
  UINT n = 0;
  while (n < 16 && dq_lists[n].handle != list)
    n++;
  if (n == 16 || !list)
    return 0;
  uintptr_t members[32];
  w32_copy(members, dq_lists[n].members, sizeof(members));
  w32_fill(&dq_lists[n], 0, sizeof(dq_lists[n]));
  for (UINT j = 0; j < 32; j++)
    if (conv_index(members[j]) < 32)
      DdeDisconnect(members[j]);
  return 1;
}
