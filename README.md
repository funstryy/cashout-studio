# YartLab — Cashout Studio Version 3.0.0

**Cashout Studio Version 3.0.0 (YartLab Edition)** is a lightweight, fast, native-engine desktop DAW rebuilt directly from the original **Cashout Studio v1.0.0** foundation — keeping the iconic Cashout Studio console feel while **stripping out the heavy local AI models** (ACE-Step, Stable Audio, YuE2, LoRA training, and Demucs separation).

## What's New in Version 3.0.0 (YartLab Edition)
- **Zero Heavy AI Bloat**: No multi-gigabyte PyTorch/CUDA model downloads or background AI orchestrator polling on startup. Launches fast on any PC.
- **Original Cashout Studio v1.0.0 Feel**: Preserves the machined vertical console rail, native multitrack DAW, mixer, piano roll, channel rack, VST3 plugin host, and live hardware monitor.
- **YartLab Branding & Studio Themes**: Updated with the YartLab mark and 5 instant hardware themes (**YartLab Ocean**, **Cashout Classic**, **Grape Studio**, **Forest Desk**, **Ember Tape**).
- **Companion Web Studio**: Use YartLab in any browser at **https://yartlab.online**.

## Quick Start
```bash
# Frontend
cd frontend && npm install && npm run build

# Backend / Desktop
cd backend && python run_desktop.py
```
