# QNX 8.0 on Windows with WSL2 + QEMU: Setup Guide

**Project:** VitalGuard (QNX Global Hackathon 2026, Robotics & Medical category)
**Author:** Arnel Perez Posadas
**Date:** December 4–5, 2026 (JST)
**Result:** QNX SDP 8.0 (patched to 8.0.6) installed in WSL2 Ubuntu 24.04, QNX 8.0 booted in QEMU with KVM, first program cross-compiled with `qcc` and run on the target over SSH.

> Privacy note: some screenshots show my email address. Blur it before publishing them on GitHub or YouTube. Never publish the license serial number.

---

## 0. Host machine

| Item | Value |
|---|---|
| Host OS | Windows 11 |
| Linux | WSL2, Ubuntu 24.04 |
| CPU / RAM given to WSL | 10 cores / 11 GB (+8 GB swap) |
| Disk free | ~945 GB |
| QNX | SDP 8.0 (Build 141, updated to GA 8.0.6), GCC 12.2 |
| Target | QEMU x86_64 VM built by `mkqnximage`, KVM accelerated |

Why WSL2: QNX's `mkqnximage` supports QEMU on Ubuntu hosts (on Windows it only supports VMware/VirtualBox), and the hackathon accepts QEMU as a target.

---

## 1. Register for the hackathon

Register at https://qnx.devpost.com ("Working solo").

![Devpost registration](screenshots/01-devpost-registration.png)

---

## 2. Fix WSL2 if it hangs (real-world troubleshooting)

**Symptom:** `wsl -d Ubuntu-24.04` hung; `Restart-Service WslService` waited forever; later error:
`Wsl/Service/CreateInstance/CreateVm/0x80072746` ("An existing connection was forcibly closed by the remote host").

![WSL service stuck](screenshots/02-wsl-service-stuck.png)

**What fixed it (Administrator PowerShell):**

```powershell
# Kill the stuck service (PID from: sc.exe queryex WslService)
taskkill /F /PID <pid>
Restart-Service vmcompute
wsl --update            # updated WSL to 3.0.5
```

**Root cause:** `%USERPROFILE%\.wslconfig` had `networkingMode=mirrored` and `dnsTunneling=true`. Back it up and remove those two lines:

```powershell
Copy-Item $env:USERPROFILE\.wslconfig $env:USERPROFILE\.wslconfig.bak
@"
[wsl2]
processors=10
memory=11GB
swap=8GB
"@ | Set-Content $env:USERPROFILE\.wslconfig
```

Then a **full** shutdown (Shift + Shut down) and power on. Test:

```powershell
wsl -d Ubuntu-24.04 -- echo hello   # prints: hello
```

---

## 3. Check Ubuntu and install QEMU

```bash
ls -l /dev/kvm            # exists -> hardware acceleration available
nproc && free -h && df -h ~

sudo apt update
sudo apt install -y qemu-system qemu-utils qemu-user qemu-user-binfmt \
  qemu-block-extra libvirt-daemon-system libvirt-clients libguestfs-tools bridge-utils
sudo usermod -aG kvm,libvirt $USER
sudo apt install -y net-tools   # provides 'arp', needed by mkqnximage --getip
```

Restart WSL (`wsl --shutdown`), then `groups` must list `kvm` and `libvirt`.

---

## 4. Get the free QNX license (QNX Everywhere)

1. Request the free non-commercial license at https://www.qnx.com/getqnx (confirmation email arrives from QNX Licenses).
2. Open https://www.qnx.com/account/dashboard and **Accept** the license.

![Accept license](screenshots/03-myqnx-accept-license.png)
![License agreement recorded](screenshots/04-license-agreement-recorded.png)

3. Select the license and choose **Deploy Selected Products to Users**, deploying it to your own account.

![Deploy menu](screenshots/05-deploy-license-menu.png)
![Deployed](screenshots/06-license-deployed.png)

---

## 5. Install the QNX Software Center (Linux) in WSL

Download **QNX Software Center 2.0.4 – Linux Hosts** from https://www.qnx.com/download/group.html?programid=29178 (saved to `C:\SecureData_WHITE_PC\DEV\QNX`).

![Download Software Center](screenshots/07-download-software-center-linux.png)

```bash
cd ~
cp /mnt/c/SecureData_WHITE_PC/DEV/QNX/qnx-setup-*linux*.run ~/
chmod +x qnx-setup-*linux*.run
./qnx-setup-*linux*.run      # accept, default path /home/unix/qnx
```

The GUI opens on the Windows desktop through WSLg. `Gtk-CRITICAL ... GtkScrollbar` messages in the terminal are harmless.

![Software Center login](screenshots/08-software-center-login.png)
![Software Center welcome](screenshots/09-software-center-welcome.png)

Tip: leave "Save password to disk" unchecked in WSL (it can trigger a keyring prompt that hangs).

---

## 6. Install QNX SDP 8.0

**Add Installation…** → expand **QNX Software Development Platform 8.0** → select the main **QNX Software Development Platform 8.0** (Stable, Build 141). Other entries (Foundational Vehicle Software Platform, QNX OS for Safety) are marked INACCESSIBLE for the free license.

![Wizard](screenshots/10-new-installation-wizard.png)
![8.0 expanded](screenshots/11-sdp80-packages-expanded.png)
![8.0 selected](screenshots/12-sdp80-selected.png)

- Installation folder: `/home/unix/qnx800`
- Update policy: **Conservative** (installs all latest updates on first install, then keeps the setup stable)

![Installation properties](screenshots/13-installation-properties.png)
![Update policy](screenshots/14-update-policy-options.png)

Leave **Phantom Install** unchecked. Installed size: 6.5 GB.

![Install items](screenshots/15-install-items-dependency-ok.png)
![Review packages](screenshots/16-review-packages-6-5GB.png)
![Review licenses](screenshots/17-review-licenses.png)
![Installing](screenshots/18-installing-software.png)

Result: base Build 141 patched up to **GA 8.0.6** (GCC 12.2, GDB 14.2, mkqnximage 8.0.6, kernel/libc 8.0.6, Python 3.13, OpenSSH). The full list is in `installed-packages.txt`.

![Installed](screenshots/19-installed-sdp80.png)

**Verify Installation** → "all packages unmodified".

![Verifying](screenshots/20-verify-installation-running.png)
![Verified](screenshots/21-installation-verified.png)

The terminal that launched the Software Center keeps printing its log over the prompt; it is not frozen. Open a new terminal tab for further work.

![Software Center log in terminal](screenshots/22-terminal-software-center-log.png)

---

## 7. Check the toolchain

```bash
source ~/qnx800/qnxsdp-env.sh       # needed in every new terminal
echo 'source ~/qnx800/qnxsdp-env.sh' >> ~/.bashrc   # optional: load automatically
qcc -V
```

Expected targets include `12.2.0,gcc_ntox86_64 (default)` and `gcc_ntoaarch64le`.

---

## 8. Boot QNX 8.0 in QEMU

```bash
mkdir -p ~/qnx-vm && cd ~/qnx-vm
mkqnximage --type=qemu --arch=x86_64 --run
```

Boot ends with `Startup complete` and `QNX noname 8.0.0 ... x86pc x86_64`. Exit QEMU with **Ctrl+A, then X**.

![QNX booted](screenshots/23-qnx-booted-in-qemu.png)

Inside QNX:

```sh
uname -a      # QNX noname 8.0.0 2026/10/30-09:10:05EDT x86pc x86_64
pidin | head -20
```

How to read `pidin`: `prio` is priority + policy (`10r` = 10 round-robin, `0f` = FIFO, `255i` = interrupt thread); `STATE RECEIVE` = server blocked in `MsgReceive()` on a channel (QNX message passing).

Get the VM IP from the host:

```bash
cd ~/qnx-vm && mkqnximage --getip    # 192.168.122.190
```

Default test accounts in mkqnximage images: root, qnxuser, user1–user6, password = username. Root SSH login is enabled (intentional dev-image insecurity).

---

## 9. First QNX program (cross-compile, copy, run)

```bash
mkdir -p ~/vitalguard && cd ~/vitalguard
cat > hello.c << 'EOF'
#include <stdio.h>
int main(void) {
    printf("Hello from QNX! I am VitalGuard, running on a real-time OS.\n");
    return 0;
}
EOF
qcc -Vgcc_ntox86_64 -o hello hello.c
file hello      # ELF 64-bit ... interpreter /usr/lib/ldqnx-64.so.2
scp hello root@192.168.122.190:/tmp/
ssh root@192.168.122.190 /tmp/hello
```

Output:

```
Hello from QNX! I am VitalGuard, running on a real-time OS.
```

---

## Next steps

1. Password-free SSH (`mkqnximage --ssh-ident=...`) for a fast build → deploy loop
2. GitHub repo with open-source license and README
3. VitalGuard v0.1: sensor process → alarm engine via QNX message passing
