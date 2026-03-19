#!/bin/bash
# ============================================================
# Zephyr RTOS Development Environment Setup
# For: ConnectX-6 Dx MISRA C 2023 Dashboard
# Run: bash ~/connectx6dx/setup_zephyr.sh
# ============================================================
set -e

echo "═══════════════════════════════════════════════════"
echo "  Step 1/5 — Installing system dependencies"
echo "═══════════════════════════════════════════════════"
sudo apt-get update -qq
sudo apt-get install -y cmake ninja-build gperf ccache dfu-util \
    device-tree-compiler wget python3-venv python3-pip \
    xz-utils file make gcc g++ libsdl2-dev

echo ""
echo "═══════════════════════════════════════════════════"
echo "  Step 2/5 — Installing west (Zephyr meta-tool)"
echo "═══════════════════════════════════════════════════"
sudo apt-get install -y python3-full python3-venv

VENV_DIR="$HOME/.zephyr-venv"
if [ ! -d "$VENV_DIR" ]; then
    python3 -m venv "$VENV_DIR"
    echo "  Created venv at $VENV_DIR"
fi

source "$VENV_DIR/bin/activate"
pip install west

# Make activation permanent
if ! grep -q 'zephyr-venv' ~/.bashrc 2>/dev/null; then
    echo "source $VENV_DIR/bin/activate" >> ~/.bashrc
    echo "  Added venv activation to ~/.bashrc"
fi

west --version
echo "  ✅ west installed in venv"

echo ""
echo "═══════════════════════════════════════════════════"
echo "  Step 3/5 — Initializing Zephyr workspace"
echo "═══════════════════════════════════════════════════"
if [ -d "$HOME/zephyrproject" ]; then
    echo "  ~/zephyrproject already exists — skipping init"
else
    west init ~/zephyrproject
    echo "  ✅ Workspace initialized"
fi

cd ~/zephyrproject
echo "  Running west update (this downloads Zephyr modules — may take 10-15 min)..."
west update
echo "  ✅ Modules updated"

echo ""
echo "═══════════════════════════════════════════════════"
echo "  Step 4/5 — Installing Zephyr Python dependencies"
echo "═══════════════════════════════════════════════════"
pip install -r ~/zephyrproject/zephyr/scripts/requirements.txt
echo "  ✅ Python dependencies installed"

echo ""
echo "═══════════════════════════════════════════════════"
echo "  Step 5/5 — Installing Zephyr SDK (toolchain)"
echo "═══════════════════════════════════════════════════"
ZEPHYR_SDK_VERSION="0.16.8"
SDK_DIR="$HOME/zephyr-sdk-${ZEPHYR_SDK_VERSION}"

if [ -d "$SDK_DIR" ]; then
    echo "  SDK already installed at $SDK_DIR — skipping"
else
    cd /tmp
    wget -q --show-progress \
        "https://github.com/zephyrproject-rtos/sdk-ng/releases/download/v${ZEPHYR_SDK_VERSION}/zephyr-sdk-${ZEPHYR_SDK_VERSION}_linux-x86_64_minimal.tar.xz"
    tar xf "zephyr-sdk-${ZEPHYR_SDK_VERSION}_linux-x86_64_minimal.tar.xz" -C "$HOME"

    # Install host tools and the toolchain for native_posix
    cd "$SDK_DIR"
    ./setup.sh -h  # Host tools only (no prompts)

    echo "  ✅ Zephyr SDK ${ZEPHYR_SDK_VERSION} installed"
    rm -f "/tmp/zephyr-sdk-${ZEPHYR_SDK_VERSION}_linux-x86_64_minimal.tar.xz"
fi

echo ""
echo "═══════════════════════════════════════════════════"
echo "  ✅  SETUP COMPLETE"
echo "═══════════════════════════════════════════════════"
echo ""
echo "  ZEPHYR_BASE: $HOME/zephyrproject/zephyr"
echo "  west:        $(which west)"
echo "  SDK:         $SDK_DIR"
echo ""
echo "  To verify, run:"
echo "    source ~/.bashrc"
echo "    export ZEPHYR_BASE=~/zephyrproject/zephyr"
echo "    west build -b native_posix ~/zephyrproject/zephyr/samples/hello_world"
echo ""
echo "  Then update the dashboard Settings tab:"
echo "    west path:    $VENV_DIR/bin/west"
echo "    ZEPHYR_BASE:  $HOME/zephyrproject/zephyr"
echo ""
