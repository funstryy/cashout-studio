# Offline verification (2.1)

Date: 2026-12-09. Script: `scripts/verify_offline.py`.

## Method

The backend (and the native engine it starts) is launched with every outbound
HTTP proxy pointed at a dead port (`127.0.0.1:9`) and loopback exempted
(`NO_PROXY=127.0.0.1,localhost`). Any attempt to reach the network therefore
fails, while local requests work normally. The script then exercises the
ordinary DAW workflows through the real API.

This is a deterministic simulation of "no network". Fully disconnecting the
machine is a manual step, and the desktop WebView itself was not driven
interactively in this run (the frontend was served and the API workflows were
executed).

## Results (actual run)

```
ok   frontend served from disk
ok   project created
ok   project saved and reopened
ok   native render produced a track
ok   automation was applied
ok   native effect was applied
ok   rendered WAV is readable - 770092 bytes, rms 0.00140
ok   midi devices enumerated offline - 2 device(s)
ok   edition reported offline

all offline checks passed (outbound HTTP blocked, loopback only)
```

Covered: serving the application, project create/save/reopen (including an
automation clip surviving the round trip), native synth + native effect +
automation rendering through the engine, reading the rendered WAV, MIDI device
enumeration and edition reporting - all with outbound HTTP blocked.

## Not covered

- The AI features: they keep their existing model/provider requirements and
  were not run (no models on this machine). "Fails gracefully offline" for
  them is not verified here.
- Interactive desktop UI use with the network physically disabled.
- Audio input/output devices (no capture was performed).

## Reproduce

```powershell
cd "Cashout Studio V2.0.0"
backend\.venv\Scripts\python.exe scripts\verify_offline.py
```
