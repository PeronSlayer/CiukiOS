# fx-updopen: the CiukiOS Update centre never opens at boot

Behaviour reference: Windows Update does not open its window by itself; a notification offers "Restart now" for a staged package.

Defect: `desk_recovery_tick` (apps/desktop/recovery.c) treated the first status poll of a session as a change (statics zero) and launched the "update" task whenever the phase was not IDLE. The kernel keeps reporting phase DONE after an install, so the centre opened at every start.

Decision: the first successful poll only records the state and raises the one-shot notification (a staged PENDING package keeps "Restart now"). The centre is launched, or focused when open, only on a transition seen in the session: a new sequence or target, or a phase moving into VERIFY, COPY, FINALIZE, PENDING or FAILED. DONE alone never opens it. This keeps the `scripts/ciuki_deploy.py` flow (staging over SSH or from the centre opens it).

Test: `tests/host/desktop/update_open_test.c`, group `open` of `tests/host/test_updateux.py` (fails on the previous code at the first-poll DONE case).
