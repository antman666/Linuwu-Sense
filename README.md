# Unofficial Linux Kernel Module for Acer Gaming RGB Keyboard Backlight and Turbo Mode (Acer Predator, Nitro)
The code base is still in its early stages, as I’ve just started working on developing this kernel module. It's a bit messy at the moment, but I’m hopeful that, with your help, we can collaborate to improve its structure and make it more organized over time.

Inspired by [acer-predator-turbo](https://github.com/JafarAkhondali/acer-predator-turbo-and-rgb-keyboard-linux-module), which has a similar goal, this project was born out of my own challenges. I faced issues detecting the Turbo key and ended up using [acer_wmi](https://github.com/torvalds/linux/blob/master/drivers/platform/x86/acer-wmi.c), but it lacked key features like RGB , custom fan support, battery limiter, and more. As a result, I decided to implement these missing features in my own project. This driver is not a generic Acer driver and not an acer_wmi fork: it only binds to the Acer Predator/Nitro models listed below and refuses to load on any other machine.

## 🚀 Installation

### Preferred: install through your distribution package manager

Use the `linuwu-sense-dkms` package provided for your distribution whenever
available. A DKMS package should install the module sources and a rendered
`dkms.conf` into `/usr/src/linuwu-sense-<version>` and depend on `dkms`.
The distribution's DKMS integration then registers, builds, installs, upgrades,
and removes the module. Do not call `make install` or `make uninstall` for a
package-manager-owned installation.

Install the kernel development files that match every kernel you want DKMS to
build for. The package itself should not depend on a particular distribution's
kernel-header package: kernels and their header packages are selected by the
system administrator and the distribution package manager.

On Arch Linux, the `dkms` package provides the pacman hooks for DKMS module
installation, kernel upgrades, and removal. The Linuwu-Sense DKMS package only
needs to place its source tree and `dkms.conf` under `/usr/src`; it must not
install a second project-specific DKMS hook or call DKMS from a pacman `.install`
script.

### Manual source-checkout fallback

This path is for users building directly from a source checkout, not for
package-manager-owned installations. Install DKMS and the development files
for the target kernel first, then run:

```bash
git clone https://github.com/0x7375646F/Linuwu-Sense.git
cd Linuwu-Sense
make
sudo make install
sudo modprobe linuwu_sense
```

`make` builds against the running kernel by default. Set `KDIR` to use another
prepared kernel build directory. For a local, non-DKMS build against a Clang
kernel, pass `LLVM=1`; current DKMS versions detect Clang-built kernels and add
the appropriate LLVM setting automatically.

To remove a manual source-checkout installation:

```bash
sudo make uninstall
```

For a package-manager installation, remove `linuwu-sense-dkms` with the same
package manager that installed it. Do not manually delete files under
`/usr/src` or `/lib/modules`; DKMS and the package manager own those files.

For Secure Boot signing and key enrollment, see [`docs/secure-boot.md`](docs/secure-boot.md).

### Driver ownership and module loading

Linuwu-Sense binds the Acer WMI devices it needs through the Linux WMI bus and the driver core. The kernel decides device ownership: a WMI device is bound to at most one driver, and this driver never unloads, blacklists or replaces another driver. The upstream `acer_wmi` module uses the legacy ACPI-WMI interface and does not register a WMI device driver, so it does not take the WMI devices away from Linuwu-Sense. It still talks to the same firmware through its own interface, so running both drivers at the same time is not supported. If `acer_wmi` is active on your system and you do not want that, change your own module configuration; this project does not modify your system's module policy.

The sysfs controls are owned by root and writable by root only by default. If you want to give a group write access (for example for a GUI frontend), configure that yourself with a systemd-tmpfiles or udev rule for the paths below.

> **⚠️ Warning!**
> ## Use at your own risk! This driver is independently developed through reverse engineering the official PredatorSense app, without any involvement from Acer. It interacts with low-level WMI methods, which may not be tested across all models.

## ✅ Supported devices
Linuwu-Sense only targets Acer Predator/Nitro laptops. It is not a generic Acer driver: the module refuses to load unless the machine matches one of the listed DMI entries in the driver. There is no `force_*`, `predator_v4` or `nitro_v4` module parameter to bypass this check.

**Predator:** PH315-53, PHN16-71, PHN16-72, PH16-71, PH18-71, PTX17-71

**Nitro:** AN16-41, AN16-42, AN16-43, AN515-58, AN515-55, ANV16-41, ANV15-41, ANV15-51

Only Predator PHN16-71 is fully supported. The other models are matched by the code, but the controls listed below are only available when the model supports them.

## ⚙️ Feature configuration

The DMI table only selects the supported machine and its Acer interface
family. It no longer describes which features the machine has: at load time
the driver queries the firmware for every feature that was not explicitly
disabled and enables a feature only when the query produced a definite
positive result.

`feature=` is therefore an opt-out. `.enable=0` disables a feature before it
is verified, while `.enable=1` and "not mentioned at all" are equivalent and
leave the decision to the hardware evidence. A feature that the firmware does
not answer, or for which a required WMI endpoint is missing, stays disabled:

```text
# /etc/modprobe.d/linuwu-sense.conf

# do not expose fan control, even if the firmware answers
options linuwu_sense feature=fan_control.enable=0

# set keyboard colours; no enable=1 is needed anymore
options linuwu_sense options=keyboard_4zone.firstzone=ff8800
```

The leading `options` is the modprobe.d directive; the `options=` after the
module name is the driver parameter.

- `feature=<feature>.enable=0|1` only accepts `enable`; anything else is
  ignored with a warning. The last value for a feature wins.
- `options=<feature>.<option>=<value>` carries feature specific values. It
  is ignored when the feature is disabled or unavailable.
- `keyboard_4zone` supports `firstzone` to `fourthzone` as `RRGGBB` (or
  `0xRRGGBB`).
- Features: `fan_tach`, `fan_control`, `thermal_profile`,
  `keyboard_4zone`, `battery_health`, `battery_calibration`, `usb_charging`,
  `backlight_timeout`, `boot_animation`, `lcd_override`.

The endpoint each feature needs and the evidence collected for it:

| feature | endpoint | evidence |
|---|---|---|
| `fan_tach` | GAMING | supported sensor bitmap |
| `fan_control` | GAMING | fan mode read per channel; Method 17 manual duty setpoint read is probed independently, and Method 16 write/readback confirmation is tracked separately |
| `thermal_profile` | GAMING | supported platform profile choices |
| `keyboard_4zone` | GAMING | independent backlight and per-zone GET evidence; partial read support is retained |
| `battery_health` | BATTERY | battery health mode query |
| `battery_calibration` | BATTERY | battery calibration mode query |
| `usb_charging` | APGE | USB charging percentage |
| `backlight_timeout` | APGE | backlight timeout state |
| `boot_animation` | GAMING | boot animation sound state |
| `lcd_override` | GAMING | LCD override state |

The verification reads the firmware state; it does not write to the EC. A
successful read is enough to expose a writable feature: the driver does not
pre-flight its write path. Setup still tries to put the fans into a known mode,
but a failure there is only logged; a later write returns the firmware error
and the feature stays available. The read and write halves are still tracked
separately: a successful write is recorded in the debugfs state, and before
that the control is shown as `write=unver`.

`write=yes` means the WMI SET path returned success and every response field
whose meaning is established by the protocol passed validation. For commands
whose response payload semantics are not established (for example, per-zone
RGB writes), the driver validates the WMI call and minimum response shape but
does not claim that the EC physically applied the requested value. A readback,
where available, is separate evidence. Fan Method 17 is probed independently
and exposes the stored manual duty setpoint only while the fan is in manual
mode; `pwm_write_readback` separately records Method 16 writes whose requested
setpoint was confirmed by Method 17. The LCD override SET payload is currently
shape-checked but its status-field semantics have not been established, so
`write=yes` for that operation confirms the WMI call, not the EC's final state.

A missing WMI endpoint no longer disables the whole driver. Only the features
that declare the missing endpoint are deferred; the remaining features and the
hotkey input keep working. A runtime endpoint removal does not re-run the
verification: operations that need the removed endpoint fail with `-ENODEV`,
the verified feature set stays unchanged, and the debugfs dump shows both the
setup and the live endpoint masks.

> **Behaviour change:** features that used to be off by default can now be
> enabled automatically when the firmware reports them, and a feature that
> used to be on by default is no longer exposed when the firmware query does
> not produce a definite positive result. Use
> `feature=<name>.enable=0` to restore the old behaviour for a specific
> feature.

The module no longer reads or writes any file. The static keyboard defaults
come from `options=` at module load; runtime LED changes are not written back.

`test_mode` is 0 by default and can be enabled at load time or at runtime:

```bash
sudo modprobe linuwu_sense test_mode=1
echo 1 | sudo tee /sys/module/linuwu_sense/parameters/test_mode
```

It only raises driver detail logs from debug to info; it does not change the
effective feature set. The detailed capability state is available read-only at
`/sys/kernel/debug/linuwu_sense/capabilities`; it reports the endpoint
dependencies, the disabled/available/effective masks and the read/write
evidence collected by the verification.

## 🛠️ Usage
# Example Usage and Configuration

Thermal profiles can be switched through `/sys/firmware/acpi/platform_profile`. The available choices are read from the firmware and mapped to the matching Predator/Nitro thermal profile. On Predator models the driver also follows the current power source and the Turbo hotkey cycles through the available profiles. ⚡💻 Customize it to fit your preferences! 🌟

---

For **Predator** laptops, the following path is used: `/sys/module/linuwu_sense/drivers/platform:linuwu-sense/linuwu-sense/predator_sense`

For **Nitro** laptops, the following path is used: `/sys/module/linuwu_sense/drivers/platform:linuwu-sense/linuwu-sense/nitro_sense`

predator_sense – The Predator controls provided by this driver: LCD override, fan speed, turbo mode, battery limiter, battery calibration, USB charging, backlight timeout and boot animation sound. Only the controls supported by the model are shown.

nitro_sense – The equivalent controls on Nitro laptops. Which files are available depends on the model.

four_zoned_kb – If your keyboard is four-zoned, this directory provides support for it. Unfortunately, there is no support for per-key RGB keyboards.
Here is how to interact with the Virtual Filesystems (VFS) mounted in this path:

### **0. Thermal Profiles (Nitro users especially who don't have switch key) 🚀**

Some acer nitro laptops don't come up with the thermal profile switch button in this case we manually need to set it:

To probe the current thermal profile:

`cat /sys/firmware/acpi/platform_profile`

To check the supported thermal profile:

`cat /sys/firmware/acpi/platform_profile_choices`

To switch the platform profile:

`echo balanced | sudo tee /sys/firmware/acpi/platform_profile`

Replace the balanced with the supported profile you have.

#### **1. Backlight Timeout ⏰**

This feature turns off the keyboard RGB after 30 seconds of idle mode.

- **0** – Disabled
- **1** – Enabled

To check the current status, use:

`cat /sys/module/linuwu_sense/drivers/platform:linuwu-sense/linuwu-sense/predator_sense/backlight_timeout`

To change the state, use:

`echo 1 | sudo tee /sys/module/linuwu_sense/drivers/platform:linuwu-sense/linuwu-sense/predator_sense/backlight_timeout`

---

#### **2. Battery Calibration 🔋**

This function calibrates your battery to provide a more accurate percentage reading. It involves charging the battery to 100%, draining it to 0%, and recharging it back to 100%. **Do not unplug the laptop from AC power during calibration.**

- **1** – Start calibration
- **0** – Stop calibration

To check the current status:

`cat /sys/module/linuwu_sense/drivers/platform:linuwu-sense/linuwu-sense/predator_sense/battery_calibration`

To change the state:

`echo 1 | sudo tee /sys/module/linuwu_sense/drivers/platform:linuwu-sense/linuwu-sense/predator_sense/battery_calibration`

---

#### **3. Battery Limiter ⚡**

Limits battery charging to 80%, preserving battery health for laptops primarily used while plugged into AC power. The limit is exposed on the standard power_supply property of the ACPI battery, so it is also used by generic userspace tools like GNOME's or KDE's battery settings:

`/sys/class/power_supply/BAT0/charge_control_end_threshold`

The firmware only supports a fixed 80% limit, so written values are rounded to the nearest supported threshold:

- **80** – limit charging to 80%
- **100** – no limit (default)
- Any value in between is rounded: values up to 90 enable the limit, values above disable it.

To check the current status:

`cat /sys/class/power_supply/BAT0/charge_control_end_threshold`

To enable the limit:

`echo 80 | sudo tee /sys/class/power_supply/BAT0/charge_control_end_threshold`

To disable it:

`echo 100 | sudo tee /sys/class/power_supply/BAT0/charge_control_end_threshold`

Replace `BAT0` with the name of your battery if it is different.

---

#### **4. Boot Animation Sound 🎶**

Enables or disables custom boot animation and sound.

- **1** – Enabled
- **0** – Disabled

To check the current status:

`cat /sys/module/linuwu_sense/drivers/platform:linuwu-sense/linuwu-sense/predator_sense/boot_animation_sound`

To change the state:

`echo 0 | sudo tee /sys/module/linuwu_sense/drivers/platform:linuwu-sense/linuwu-sense/predator_sense/boot_animation_sound`

---

#### **5. Fan Speed  🌬️**

Fan monitoring and fan control are provided through the Linux hwmon
subsystem. The device is named `acer`, find it with:

`grep -l acer /sys/class/hwmon/*/name`

The channels are `fan1`/`pwm1` for the CPU fan and `fan2`/`pwm2` for the GPU
fan, temperatures are `temp1` (CPU), `temp2` (GPU) and `temp3` (external):

- **`fan[12]_input`** – current fan speed in RPM (read only).
- **`temp[123]_input`** – current temperature in millidegrees (read only).
- **`pwm[12]`** – manual fan duty cycle, 0-255. Writing a value switches the
  fan to manual mode and applies the scaled duty cycle. The value can only be
  read back in manual mode; in automatic or full-speed mode the firmware does
  not expose the current duty, so reading it fails with `ENODATA`.
- **`pwm[12]_enable`** – fan control mode: **0** = full speed, **1** = manual
  (`pwmN`), **2** = automatic.

Example (set the CPU fan to about 50% and the GPU fan to about 70%, assuming
`hwmon3` is the `acer` device):

`echo 1 | sudo tee /sys/class/hwmon/hwmon3/pwm1_enable`

`echo 128 | sudo tee /sys/class/hwmon/hwmon3/pwm1`

`echo 178 | sudo tee /sys/class/hwmon/hwmon3/pwm2`

Unloading the driver, or removing the gaming WMI endpoint, returns every
controlled fan to automatic mode.

---

#### **6. LCD Override 🖥️**

Reduces LCD latency and minimizes ghosting.

- **1** – Enabled
- **0** – Disabled

To check the current status:

`cat /sys/module/linuwu_sense/drivers/platform:linuwu-sense/linuwu-sense/predator_sense/lcd_override`

To change the state:

`echo 1 | sudo tee /sys/module/linuwu_sense/drivers/platform:linuwu-sense/linuwu-sense/predator_sense/lcd_override`

---

#### **7. USB Charging ⚡**

Allows the USB charging port to provide power even when the laptop is off.

- **0** – Disabled
- **10** – Provides power until battery reaches 10%
- **20** – Provides power until battery reaches 20%
- **30** – Provides power until battery reaches 30%

To check the current status:

`cat /sys/module/linuwu_sense/drivers/platform:linuwu-sense/linuwu-sense/predator_sense/usb_charging`

To change the state:

`echo 20 | sudo tee /sys/module/linuwu_sense/drivers/platform:linuwu-sense/linuwu-sense/predator_sense/usb_charging`

---
## 💻 Keyboard Configuration 

The four-zone keyboard backlight is exposed through the Linux LED subsystem:
one multicolor LED class device per zone under `/sys/class/leds/`. The device
names follow the zoned keyboard backlight naming scheme from
`Documentation/leds/leds-class.rst`:

```
linuwu-sense:rgb:kbd_zoned_backlight-zone1
linuwu-sense:rgb:kbd_zoned_backlight-zone2
linuwu-sense:rgb:kbd_zoned_backlight-zone3
linuwu-sense:rgb:kbd_zoned_backlight-zone4
```

The zones are named positionally, in the order of the firmware zone
selectors. Each zone LED provides the standard multicolor attributes:

- `multi_intensity` (write `R G B` with values 0-255) sets the zone color.
- `multi_index` reads back the color order, which is `red green blue`.
- `brightness` (0-255) dims the zone. The firmware only has one brightness for
  all zones, so the driver maps the per-zone LED brightness onto the color
  intensity in software.
- `max_brightness` is 255.

Example, set the first zone to `4287f5` at full brightness:

`echo 66 135 245 | sudo tee /sys/class/leds/linuwu-sense:rgb:kbd_zoned_backlight-zone1/multi_intensity`

Writing a zone color switches the keyboard into the per-zone static mode.

### **Acer effect mode (`four_zone_mode`) ✨**

The `four_zone_mode` vendor attribute under

`/sys/module/linuwu_sense/drivers/platform:linuwu-sense/linuwu-sense/four_zoned_kb/four_zone_mode`

keeps the Acer specific lighting effects which the LED subsystem cannot
express. The format is unchanged and takes seven parameters:

- **Parameters:**
    
    - **Mode (0-7):** Lighting effect type (e.g., static, breathing, wave).
    - **Speed (0-9):** Speed of the effect (if applicable).
    - **Brightness (0-100):** Intensity of the lighting effect.
    - **Direction (1-2):** Direction of the effect (1 = right to left, 2 = left to right).
    - **Red (0-255), Green (0-255), Blue (0-255):** RGB color values.
- **Modes:**
    
    - **0:** Static Mode – Fixed color, no animation.
    - **1:** Breathing Mode – Color fades in and out.
    - **2:** Neon Mode – Neon glow effect, fixed color (black), direction ignored.
    - **3:** Wave Mode – Wave-like effect, color transitions across the keyboard.
    - **4:** Shifting Mode – Shifting light effect, full control over speed, direction, and color.
    - **5:** Zoom Mode – Zoom effect, direction ignored.
    - **6:** Meteor Mode – Meteor-like effect, direction ignored.
    - **7:** Twinkling Mode – Twinkling light effect, direction ignored.
- **Example Command:**
    
    Set to **Neon Mode** with speed 1, full brightness, and top-to-bottom direction:
    
    `echo 3,1,100,2,0,0,0 | sudo tee /sys/module/linuwu_sense/drivers/platform:linuwu-sense/linuwu-sense/four_zoned_kb/four_zone_mode`
    
    **Explanation:**
    
    - `3`: Neon Mode
    - `1`: Speed (1)
    - `100`: Full brightness
    - `2`: Direction (top to bottom)
    - `0`: Red (black for Neon)
    - `0`: Green (black for Neon)
    - `0`: Blue (black for Neon)
 
The module does not read or write any file, and it does not save runtime
keyboard state. To restore a static zone colour layout at boot, put the values
in `options=` in `/etc/modprobe.d/linuwu-sense.conf`; the driver applies them
when the module loads. Runtime changes made through the LED class interface are
not written back automatically. The optional systemd unit in
`contrib/systemd/linuwu_sense-unload.service` is not required for persistence;
it only attempts to unload the module at shutdown if you choose to install it.

## GUI (third-party)
The following projects are separate third-party frontends that talk to this module:
- [Div Acer Manager Max By PXDiv](https://github.com/PXDiv/Div-Acer-Manager-Max)
- [GUI LinuwuSense By KumarVivek](https://github.com/kumarvivek1752/Linuwu-Sense-GUI/tree/main)

## License
GNU General Public License v3

### 💖 Donations
Donations are completely optional but show your love for open-source development and motivate me to add more features to this project!
USDT (BEP20 - BNB Smart Chain): 0xDA7aa42B9Fc3041F20f4Ec828A70E9bDD54A6822
