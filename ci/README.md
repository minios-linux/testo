# CI

## GitHub Actions artifacts

`Build artifacts` runs on a `release/**` branch, a `v*` tag or from **Actions → Build artifacts →
Run workflow**. GitHub only offers manual dispatch once the workflow is in the
default branch. Select the branch or tag to build; downloads are attached to
that run, under **Artifacts**.

| Download | Contents |
| --- | --- |
| `linux-{x64,arm64}-DEB` | Native Debian packages for the interpreter, NN server, CPU runtime/models, recorder, and QEMU/Hyper-V Guest Additions |
| `linux-{x64,arm64}-RPM` | The corresponding native Fedora RPMs |
| `arch-x64` | Four Arch packages built with `makepkg` |
| `windows-x64` | Interpreter and CPU NN server MSI, plus QEMU/Hyper-V Guest Additions MSI |
| `windows-Win32` | 32-bit QEMU/Hyper-V Guest Additions MSI |
| `guest-additions-iso` | QEMU and Hyper-V installation media: x86 media with DEB, RPM and both MSI architectures; separate ARM64 Linux media under `arm/` |

DEB/RPM variants of Guest Additions are in separate `qemu/` and `hyperv/`
directories. Use the one for the guest's hypervisor. The ISO job takes its
installers from the same run and verifies each image's file list. Actions
uses hosted runners and does not need the ISO library or Windows VM template
used by the original Testo-based CI. The workflow does not publish releases.

## Arch Linux (x86_64)

From the repository root, prepare a source archive from the current commit:

```sh
cd "$(bash ci/arch/prepare.sh "$(dirname "$PWD")")"
makepkg --syncdeps
```

Run `makepkg` as a regular user on Arch with `base-devel` installed.
For a clean chroot build, use `makechrootpkg -c -r /path/to/chroot` from
`devtools` with a prepared Arch build chroot instead. Both commands use the same source checksum
and package version. Uncommitted source edits are not part of the archive.

The split package produces `testo`, `testo-guest-additions`, `testo-nn-server`
and `testo-recorder`. The NN server uses Arch's ONNX Runtime package and
ships the text models. Enable the guest or NN systemd service on the
machine that needs it.

`WIN10_TEMPLATE_PATH` is a manually prepared VM with the following software installed:

- VS 2019
- git
- cmake 3.19.2
- python 3.7.4 (must be install for all users, otherwise the guest additions would not be able to use it)
- wix 3.11

Apart from that it's nessesary to

- disable password prompt on startup
- disable Windows Defender
