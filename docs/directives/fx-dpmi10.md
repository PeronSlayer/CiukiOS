# fx-dpmi10: DPMI functions 0A00h and 0506h/0507h refused to DOS/4GW

- **Written:** 2026-11-04 14:10 by the lead. Implementer: Codex `gpt-6.1-sol`, effort `high`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-dpmi10`, branch `wt/fx-dpmi10` from `wt/beta-img18`.
- **Evidence:** the owner's beta-img18 hardware trial; boot log in the worktree at `build/codex/t23-img18-BOOT.LOG` (`grep -a`), lead analysis `build/codex/t23-img18-analysis.md`, and the perfdos/perfgl reports in `build/codex/` where present.

The img18 log has `[dpmi] fail fn=0a00 / fn=0506 … unsupported` for Duke Nukem 3D's DOS/4GW. Check what DOS/4GW does after each refusal (fallback paths cost time or features), implement 0A00h (vendor API entry: return the documented "unsupported vendor" result or the vendor entries the research says DOS extenders query) and the DPMI 1.0 page-attribute functions 0506h/0507h as the DPMI 1.0 specification and Windows 95/98's DPMI host behave (Win9x reports DPMI 0.9: check whether 0506h must fail there and what DOS/4GW expects). Audit every other DPMI function logged as unsupported in the img18 log and list them.

## Rules

Research the primary sources first (Intel SDM, the hardware vendor documents in `third_party/` and the driver pack, the Windows 98 Resource Kit in `/home/peronslayer/Desktop/CiukiOS/build/rskt`, Microsoft documentation) and record the links and decision in `docs/validation/<id>.md`. Those of `launch-codex.sh`. Host tests only (`nice -n 19`), regressions that fail on the old code, i686 compilation; list the exact QEMU command and the serial records the next hardware trial must show. Never trade correctness for speed; keep real-time and lock rules. Report in `build/codex/<id>.md`.
