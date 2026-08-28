#!/usr/bin/env bash
# Fetch the three native dependencies + the header-only JSON lib.
# Pin to tags/commits you have tested; the versions below are known-good shapes.
set -euo pipefail
cd "$(dirname "$0")"

# Dobby — inline hook engine (ARM64)
[ -d Dobby ] || git clone --depth 1 https://github.com/jmpews/Dobby.git

# KittyMemory — module base + memory-map validation
[ -d KittyMemory ] || git clone --depth 1 https://github.com/MJx0/KittyMemory.git

# llama.cpp — on-device inference. Pin a commit you have verified against
# src/LlamaBridge.cpp (the API drifts). Example uses the default branch tip.
[ -d llama.cpp ] || git clone https://github.com/ggml-org/llama.cpp.git

# nlohmann/json single header (only needed if you also build the cloud variant)
if [ ! -f json.hpp ]; then
  curl -L -o json.hpp \
    https://github.com/nlohmann/json/releases/latest/download/json.hpp || \
    echo "json.hpp optional; skip if offline"
fi

echo "Dependencies ready under $(pwd)"
