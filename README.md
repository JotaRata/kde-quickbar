# quickbar

A Plasma 6+ panel widget that shows the active application's global menu (the same DBus app-menu protocol as KDE's built-in Global Menu), with more appearance and behavior options.
Forked from https://github.com/kevinbudz/quickbar

---
## New features

### Custom Menu Support
A new settings section allows you to create and configure custom menus for applications that don't expose a DBus menu.

Custom menus work by sending keyboard shortcuts to the active application (Wayland only). Each application can be configured individually and matched by its `AppName` using regular expressions.
<img width="813" height="684" alt="imagen" src="https://github.com/user-attachments/assets/f011d7bb-5c9f-45e8-a484-2fdbc9b960d6" />


### Application Patches
Some applications, such as Firefox and its derivatives, and Unity, expose broken or unusable DBus menus.

Application patches allow you to normalize or completely override these menus on a per-application basis, making them usable again.

Currently supported applications: Firefox, Zotero, and Unity.

### Redesigned Desktop Menu
A redesigned default desktop menu is now available when no application is selected.

It currently includes:
- **File** (Folder View only)
- **Edit**
- **View** (Folder View only)
- **Places**

<img width="506" height="475" alt="imagen" src="https://github.com/user-attachments/assets/e6764ece-a4cc-47a3-bbfe-5536c1add935" />


### Generic Menu
Applications that don't expose a DBus menu can now use a generic menu to access common actions such as Copy, Paste, and Select All.

These actions are triggered through keyboard shortcuts using the new API.

### Window Name Button
The window name button now provides access to KDE's KWin window controls menu (normally accessible with `Alt+F3`).

When the desktop is selected, it also displays system management and power options, similar to the macOS menu bar.
<img width="612" height="420" alt="imagen" src="https://github.com/user-attachments/assets/9c89e27f-4a2f-40e7-87af-ae9311039244" />


As always, please report any bugs you encounter.

Special thanks to the original creator of this project: https://github.com/kevinbudz/quickbar

## Installation

```bash
./install.sh
```

Then restart Plasma (`kquitapp6 plasmashell && plasmashell &`) and add QuickBar from the widget gallery. For manual builds, see [`packaging/`](packaging/).



## AI Disclosure
I am currently learning C++ and began modifying this project by myself, however as is common nowadays I used AI to solve several issues, including the problem of applications with broken DBus menus. The whole "Application patches" implementation was made entirely by AI, since it's much faster than me debugging, reading documentation, etc.
Other times I asked AI to read source files of several Kwin features and summarize them so I can manually implement those features later.
As always, I end up asking AI to find bugs in my own code.
I still try to write things myself to keep learning.

---
**Original README.md below**
## Requirements

- Plasma 6.5+ (KF6 / Qt6)
- Build dependencies: `cmake`, `extra-cmake-modules`, `gcc`, `libplasma`, `plasma-workspace` (LibTaskManager), `qt6-base`, `qt6-declarative`, `kconfig`, `kcoreaddons`, `ki18n`, `kitemmodels`, `kwindowsystem`, `kirigami`, `wayland`, `plasma-wayland-protocols` (`libdbusmenuqt` is vendored)

## Installation

### Arch (AUR)

```bash
yay -S plasma6-applets-quickbar
# or: paru -S plasma6-applets-quickbar
```

### openSUSE Tumbleweed (OBS)

```bash
sudo zypper addrepo https://download.opensuse.org/repositories/home:kevinbudz/openSUSE_Tumbleweed/home:kevinbudz.repo
sudo zypper refresh
sudo zypper install quickbar
```

### Fedora 44 / Rawhide (OBS)

```bash
sudo dnf config-manager addrepo --from-repofile=https://download.opensuse.org/repositories/home:kevinbudz/Fedora_44/home:kevinbudz.repo
sudo dnf install quickbar
```

On Rawhide, replace `Fedora_44` with `Fedora_Rawhide`.

### Debian Testing / Unstable (OBS)

```bash
curl -fsSL https://download.opensuse.org/repositories/home:kevinbudz/Debian_Testing/Release.key \
  | gpg --dearmor | sudo tee /etc/apt/trusted.gpg.d/home_kevinbudz.gpg > /dev/null
echo 'deb https://download.opensuse.org/repositories/home:kevinbudz/Debian_Testing/ /' \
  | sudo tee /etc/apt/sources.list.d/home-kevinbudz.list
sudo apt update && sudo apt install quickbar
```

On Sid, replace `Debian_Testing` with `Debian_Next`.


### From source

```bash
./install.sh
```

Then restart Plasma (`kquitapp6 plasmashell && plasmashell &`) and add QuickBar from the widget gallery. For manual builds, see [`packaging/`](packaging/).
