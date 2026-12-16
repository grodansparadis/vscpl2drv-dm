# Install the driver

Packages are attached to each [release](https://github.com/grodansparadis/vscpl2drv-dm/releases), with SHA256SUMS files to check them:

| System | Package |
|--------|---------|
| Raspberry Pi OS 64-bit | `vscpl2drv-dm_x.y.z_arm64.deb` |
| Raspberry Pi OS 32-bit | `vscpl2drv-dm_x.y.z_armhf.deb` |
| Debian, Ubuntu (PC) | `vscpl2drv-dm_x.y.z_amd64.deb`, or the `.tar.gz` for other Linux systems |
| Windows (64-bit) | `vscpl2drv-dm_x.y.z-windows-x64.zip` |
| macOS 11 or later (Apple silicon and Intel) | `vscpl2drv-dm_x.y.z-macos.tar.gz` |

## Linux and the Raspberry Pi

```bash
sudo apt install ./vscpl2drv-dm_x.y.z_arm64.deb
```

The driver is installed as */var/lib/vscp/drivers/level2/libvscpl2drv-dm.so*, the man page as *vscpl2drv-dm(1)* a sample configuration as */usr/share/vscpl2drv-dm/dm.json* with the script it uses (*frost-guard.js*), and the header for [library actions](./library.md) as */usr/include/vscpl2drv-dm-action.h*.

Copy the sample configuration to */etc/vscp/* and write your rows in it:

```bash
sudo cp /usr/share/vscpl2drv-dm/dm.json /etc/vscp/dm.json
sudo nano /etc/vscp/dm.json
```

The driver logs to */var/log/vscp/vscpl2drv-dm.log* with the sample configuration: the folder must exist and be writable by the user the daemon runs as.

Scripts in files and programs are read and run as the user the daemon runs as: they must be readable (and programs runnable) by it. The sample's script is read from */etc/vscp/vscpl2drv-dm/*:

```bash
sudo mkdir -p /etc/vscp/vscpl2drv-dm
sudo cp /usr/share/vscpl2drv-dm/frost-guard.js /etc/vscp/vscpl2drv-dm/
```

## Windows

Unpack the ZIP file. *bin/vscpl2drv-dm.dll* is the driver and *share/vscpl2drv-dm/dm.json* a sample configuration. Put them where your VSCP software expects drivers and configurations, and give the paths in its driver configuration. The driver needs no other DLL. The sample reads its script from, and logs to, *C:/ProgramData/vscp/vscpl2drv-dm/*. *include/vscpl2drv-dm-action.h* is the header for [library actions](./library.md).

## macOS

Unpack the tar.gz file. *lib/libvscpl2drv-dm.dylib* is the driver (one library for Apple silicon and Intel) and *share/vscpl2drv-dm/dm.json* a sample configuration. The library is not signed: if macOS refuses to load it, remove the quarantine mark with `xattr -d com.apple.quarantine libvscpl2drv-dm.dylib`.

## Use with the VSCP daemon

Add the driver to the daemon's configuration file (*/etc/vscp/vscpd.json*), see [Configure the driver](./configure.md), and restart the daemon:

```bash
sudo systemctl restart vscpd
```

## Build from source

See [Build the driver from source](./build.md).

[filename](./bottom-copyright.md ':include')
