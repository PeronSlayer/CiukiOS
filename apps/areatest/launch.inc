/* Desktop launch transport. SPDX-License-Identifier: MIT */
static int launch(struct app *a, const char *program, const char *argument)
{
    struct ciuki_message m;
    a->want = next_serial(a); a->want_op = DESK_LAUNCH; a->got = 0;
    if (desk_launch_message(&m, a->want, program, argument && *argument ? argument : NULL)) return -EINVAL;
    m.data[0] = DESK_SHELL_VERSION;
    if (queue(a, &m)) return -EAGAIN;
    pump(a, du_now() + 15000 * MS, got_reply);   /* a queued launch answers when its worker completes */
    return a->got ? a->result : -ETIMEDOUT;
}
