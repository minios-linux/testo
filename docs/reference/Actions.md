# Actions

This pages contains the list of all available actions that can be applyed to virtual machines. Some of them can also be applyed to virtual flash drives, including `copyto`, `copyfrom`, `abort`, `print`, `snapshot create`, and `snapshot revert`.

## start

Starts a virtual machine. The virtual Machine must be stopped at the moment of the call. Starting an already started virtual machine results in an error.

```text
start
```

## stop

Stops a virtual machine, simulating power failure. The virtual machine must be running at the moment of the call. Trying to stop an already stopped virtual machine results in an error.

```text
stop
```

## shutdown

Sends the ACPI signal to a virtual machine, launching a "mild" virtual machine stop. The action waits for the virtual machine to get powered off. Waiting timeout depends on the optional argument `timeout_time_spec`. Virtual machine OS must support ACPI signal processing to make this action work. The virtual machine must be running at the moment of the action call. Trying to shutdown an already stopped virtual machine results in an error.

```text
shutdown [timeout timeout_time_spec]
```

**Arguments**:

- `timeout_time_spec` - Type: time interval or string. Timeout for the virtual machine to stop. Default value - 1 min. If the string type is used, the value inside the string must be convertible to a time interval. Inside the string [param referencing](Params.md#param-referencing) is available.

**Examples**:

```testo
  shutdown

  shutdown timeout 10m

  shutdown timeout "5m"

  #works if the value of param shutdown_timeout is convertible to a time interval
  shutdown timeout "${shutdown_timeout}"
```

## ram

Changes the amount of RAM available to a running QEMU virtual machine. The machine must declare `ram_max` when memory is expected to grow beyond its initial `ram` value. The amount is expressed as a memory size and the resulting logical size must stay between the initial `ram` and `ram_max` values.

```text
ram add <size>
ram remove <size>
```

The action is not supported by Hyper-V.

## cpu

Hot-plugs or requests removal of virtual CPUs on a running QEMU virtual machine. The number of CPUs that can be added is limited by `cpus_max`; CPUs from the initial `cpus` set are not removable. A successful `cpu add` means the virtual CPU device was added to QEMU; a guest operating system may still keep the new CPU offline until its own CPU-online policy enables it. Actual CPU unplug support depends on the guest/QEMU machine type and may be rejected by QEMU even after a CPU was hot-plugged successfully.

```text
cpu add <number>
cpu remove <number>
```

The action is not supported by Hyper-V.

## battery / charging / lid

These actions update the optional virtual power-device state declared by the matching machine attributes. Their grammar is compatible with the reference implementation:

```text
battery <0..100>
charging on|off
lid open|close
```

`battery` requires a `battery` machine attribute, `charging` requires `charging`, and `lid` requires `lid`. On QEMU they use the monitor commands `battery-set-state`, `ac-adapter-set-state`, and `lid-button-set-state` respectively. Those commands are not part of stock QEMU 10; a QEMU build without the power-control extension rejects the action explicitly. Testo does not substitute guest-side scripts or ACPI keystrokes.

Changing the charging state also republishes the current battery state so its `charging`/`discharging` flags remain consistent, matching the reference implementation.

## snapshot create / snapshot revert

Create and restore a temporary checkpoint for the current test. The actions take no arguments and are available on QEMU virtual machines and virtual flash drives.

```text
snapshot create
snapshot revert
```

`snapshot create` checkpoints **all** virtual machines and flash drives related to the current test, not only the controller whose action block contains the command. The temporary snapshot is named `<test-name>_tmp` internally and always uses a hypervisor snapshot, even when the test has `snapshots: "never"`.

`snapshot revert` restores that latest temporary checkpoint for all related controllers. If no temporary checkpoint exists, the action fails. A successful test removes the temporary checkpoint before creating its normal final test snapshot.

The checkpoint is also a resume point. If a test fails after a direct `snapshot create` action in the controller block, a retry or a later Testo invocation restores the checkpoint, fast-forwards through the direct actions to the recorded `snapshot create`, and continues with the following action. If several checkpoints are created, the latest one replaces the previous resume point. The interpreter does not descend into `macro`, `if`, `for`, or nested action blocks while locating the resume point; a checkpoint created inside one of those constructs is therefore restored but then fails with an unreachable-resume error. The same error is produced if the source was changed so the recorded position can no longer be reached.

A checkpoint taken while a VM is running includes its memory state. These actions are not supported by Hyper-V.

> The interpreter also accepts `snapshot create` and `snapshot revert` syntactically as root commands directly inside a test, but such a command is not executable without a controller and reaches a runtime error. Put the action inside a VM or flash-drive command block.

## press

Sends signals to a virtual machine, providing pressings of keyboard keys specified in `key_spec`. The `press` action also supports sending sequences of key pressings. In this case the key specifications must be divided by commas. You can adjust the sleep time interval between the pressings with the `interval_time_spec` interval. The virtual machine must be running.

```text
press <key_spec1>[,key_spec2][,key_spec3]... [interval interval_time_spec]
```

**Arguments**:

- `key_spec` - Key specification to press.
- `interval_time_spec` - Type: time interval or string. Sleep time interval between the key pressings. Default value: `30ms`. If the string type is used, the value inside the string must be convertible to a time interval. Inside the string [param referencing](Params.md#param-referencing) is available. Default value can be changed with the `TESTO_PRESS_DEFAULT_INTERVAL` param. See [here](Params.md#special-reserved-params) for more information.

### Key specification

Key specification is a special language clause and looks like this:

```text
<key_id1>[+key_id2][+key_id3]...[*number]
```

`key_id` is an identifier containing the name of a key. See [here](Language%20lexical%20elements.md#keyboard-key-literals) for a complete list of key values. `key_id` is **case-insensitive**, so for example `enter` is treated the same way as `Enter` or `ENTER`.

Key specification consists of two parts: combination of the keyboard keys **pressed simultaneously** and the number of times to press this combination. The combination part must contatin at least one `key_id`. To press several keys simultaneously you need to add more `key_ids` and divide keys with the "+" sign. The number part shows how many times the combination part must be pressed.

The number part (`number`) may be either a positive integer or a string. If the string type is used, the value inside the string must be convertible to a positive integer. Inside the string [param referencing](Params.md#param-referencing) is available.

**Key spec examples:**

- `Down` - press "Down arrow" key one time.
- `LEFTCTRL + alt + Delete` - press keys Ctrl Alt Delete simultaneously one time.
- `LEFTCTRL + alt + Delete * 1` - the same as the previous example.
- `Backspace * "6"` - press the Backspace 6 times.
- `leftalt + F2 * "${number_num}"` - press LeftAlt and F2 keys simultaneously as many times as specified in `number_num` param. Works only if the `number_num` param can be converted to a positive integer.

**`press` action examples**

```testo
  # press "Down" 6 times, then press Enter 1 time
  press Down*6, Enter

  # send key combination Ctrl Alt Delete, then press Down 2 times, then Enter 3 times
  press LeftCTRL + LEFTALT + Delete, Down*2, Enter*3
```

## hold

Hold down keyboard keys specified in `key_spec` in a virtual machine. The keys will be held until explicit call of the [`release`](#release) action. The virtual machine must be running.

```text
hold <key_spec>
```

**Arguments**:

- `key_spec` - Key specification to hold down.

**Notes**

The `hold` action has some restrictions:

1. You can't hold down keys already being held;
2. You can't finish a test with any keys being held. You must call the [`release`](#release) action before the end of the test;
3. You can't use keys being held down in [`press`](#press) actions;
4. You can't use keys being held down when typing text in [`type`](#type) actions;
5. You can't use a number of times in the `key_spec`. It is implied that keys can be held down only one time.

## release

Release keyboard keys specified in `key_spec` in a virtual machine. The keys to be released must be held down by a previously called [`hold`](#hold) action.  If no `key_spec` is specified, all the held keys are to be released.  The virtual machine must be running.

```text
release [key_spec]
```

**Arguments**:

- `key_spec` - Key specification to release.

**Notes**

The `release` action can be used with no arguments. In this case all the keys being held down are to be released. If you need to release only some of the held down keys you have to specify the `key_spec` argument.

The `release` action has some restrictions:

1. You can't release the keys that are not being held down;
2. You can't call the `release` action without a `key_spec` if there is no keys being held down;
3. You can't use a number of times in the `key_spec`. It is implied that keys can be released only one time.

**Examples**

```testo
# Hold down left ctrl and left alt
hold LeftCtrl + LeftAlt

press Delete

# Release only left ctrl
release LeftCtrl

# Release all the keys being held down (e.g. left alt)
release
```

## type

Type a text specified in `text` using the virtual machine keyboard. The virtual machine must be running. All the newline characters ('\n') in the specified text are transformed to the `Enter` key pressings. All the tab characters ('\t') a transformed to the `Tab` key pressings.

```text
type <text> [interval interval_time_spec] [autoswitch <autoswitch_key_spec>]
```

**Arguments**:

- `text` - Type: string. The text to type. Inside the string [param referencing](Params.md#param-referencing) is available.
- `interval_time_spec` - Type: time interval or string. Sleep time interval between the key pressings when typing the text. Default value: `30ms`. If the string type is used, the value inside the string must be convertible to a time interval. Inside the string [param referencing](Params.md#param-referencing) is available. Default value can be changed with the `TESTO_TYPE_DEFAULT_INTERVAL` param. See [here](Params.md#special-reserved-params) for more information.
- `autoswitch_key_spec` - Type: key combination. Enables keyboard layout autoswitching mode (see below). The key combination that Testo will press when trying to change the current keyboard layout.

**Keyboard layout autoswitching mode**

There are situations when you need to type a text containing both English and Russian letters. Prior to Testo Framework 3.0.0, the only option to do it was to emulate a real person's actions, which is not very convenient:

```testo
type "Hello "
press LeftShift + LeftAlt
type "Мир!"
```

Starting with Testo 3.0.0 you can type this kind of text much easier:

```testo
type "Hello Мир!" autoswitch LeftShift + LeftAlt
```

The algorithm here is the following:

1. Before typing the multi-layout text, Testo tries to estimate the current keyboard layout. To do that, Testo would type a few symbols and constantly check the screen state, waiting for enough information to make the decision about the current layout. If Testo failed to estimate the current layout in 10 attemts, an error would be generated.
2. Testo starts typing the text, switching automatically between layouts when necessary using the key combination specified in `autoswitch_key_spec`.

> Trying to type multi-layout text without `autoswitch` keyword will lead to an error.

**Examples**:

```testo
type "Hello world"

type "Hello ${World}"

type """Hello ${World}
    Some multiline
    string ${World} another multiline
string
"""

type "Hello world" interval 30ms

type "Hello world" interval "1s"

# works if the param value "type_interval" is convertible to a time interval
type "Hello world" interval "${type_interval}"

type "Привет world!" autoswitch LeftShift + LeftAlt
```

## mouse

Mouse-related actions are documented [here](Mouse%20actions.md).

## touch

Touch actions use QEMU's multitouch input device. Add `multitouch: true` to the
machine definition before using them. Coordinates are absolute screen pixels.
Explicit contacts are identified by a non-negative `id` and can overlap:

```testo
touch down id 0 200 150
touch down id 1 400 150
touch move id 0 250 200
touch up id 0
touch up id 1
```

`touch tap <target>` performs a short primary contact. `touch swipe <target>
<direction>` moves 300 pixels over 300 ms in 12 steps; `direction` is `left`,
`right`, `up`, or `down`. The target may be direct coordinates or any normal
mouse-selectable target (text, `img`, `imgtag`, or `js`). Selector targets accept
a `timeout` option before the swipe direction; its default is controlled by
`TESTO_TOUCH_TARGET_DEFAULT_TIMEOUT`. Direct coordinate targets do not accept a
timeout option.

```testo
touch tap 400 300
touch tap "Continue" timeout 20s
touch swipe img "list.png" timeout 15s up
```

A selectable target is resolved without first moving the mouse pointer. Touch
contact state is tracked by slot; moving or releasing an inactive slot is an
error. Coordinates outside the current screen are rejected rather than wrapped.
The current QEMU implementation is x86-only; other backends report touch input as
unsupported instead of silently emulating it with mouse events.

## step

Insert a numbered visual separator in the test log. The counter starts at `1` for each test attempt and increments for every `step` action. On a retry the counter starts from `1` again. The separator is also included in report/JUnit output. `step` is applicable to virtual machines and does not change VM state.

```text
step
```

## sleep

Unconditional sleep for specified amount of time.

```text
sleep <timeout timeout_time_spec>
```

**Arguments**

- `timeout_time_spec` - Type: time interval or string. Time period to sleep. If the string type is used, the value inside the string must be convertible to a time interval. Inside the string [param referencing](Params.md#param-referencing) is available.

**Examples**:

```testo
  sleep 10s

  # works if the param value "sleep_timeout" is convertible to a time interval.
  sleep "${sleep_timeout}"
```

## wait

Wait for an event to appear on the virtual machine screen. The event is specified in the `select_expr` argument. Waiting timeout is specified in the `timeout_time_spec` argument. If the expected event does not appear before the timeout, an error is generated. You can adjust the screen check frequency with the `interval_time_spec` argument. The virtual machine must be running.

```text
wait <select_expr> [timeout timeout_time_spec] [interval interval_time_spec]
```

**Arguments**:

- `select_expr` - Select expression (an event) to wait.
- `timeout_time_spec` - Type: time interval or string. Timeout for the `select_expr` to appear on the screen. Default value: `1m`. If the string type is used, the value inside the string must be convertible to a time interval. Inside the string [param referencing](Params.md#param-referencing) is available. Default value can be changed with the `TESTO_WAIT_DEFAULT_TIMEOUT` param. See [here](Params.md#special-reserved-params) for more information.
- `interval_time_spec` - Type: time interval or string. Time interval between the screen checks for the expected event to appear. Default value: `1s`. If the string type is used, the value inside the string must be convertible to a time interval. Inside the string [param referencing](Params.md#param-referencing) is available. Default value can be changed with the `TESTO_WAIT_DEFAULT_INTERVAL` param. See [here](Params.md#special-reserved-params) for more information.

### Select expressions for the `wait` and `check` actions

The `wait` action and `check` expression provide you with not only some basic screen checks (the presense or absense of a text or an image), but also some more coplex checks, as well as whole combinations of checks. There are three types of checks in Testo-lang:

**Basic text checks**

If you just want (or check) to simply wait for a text to appear on the screen, all you need to do is to perform a `wait` action with the following syntax:

```testo
wait "Extected string"
```

Inside the string [param referencing](Params.md#param-referencing) is available, like this:

```testo
wait "Extected string with a param value ${param}"
```

> The text must be continuous, i.e. there must be no newlines or big gaps between characters. For example, if a text consists of three words, but the third word stays too far from the first two words, then the wait for the whole text will fail.

**Basic image checks**

If you need wait (or check) for an image to appear on the screen, then you should place the `img` specifier after the `wait` (or `check`), followed by a path to the image template you want to find:

```testo
wait img "/path/to/img/to/be/searched"
```

Needles loaded with `--needles` can be selected by tag without embedding a template path in the test:

```testo
wait imgtag "login-button" timeout 30s
```

A tag may refer to more than one needle region; `wait` succeeds when any matching region is found. See [Needles](Needles.md) for the PNG/JSON format.

**Complex javascript-based checks**

For more elaborate screen checks in the `wait` (or `check`) you can use javascript selections. These selections look like javascript code snippets which must return a bool-value `true` or `false`.

If the javascript returned `true` - then `wait` and `check` actions are considered complete, and test control goes to the next action. Otherwise `wait` and `check` processing continues until a `true` is returned or a timeout is due. Any other returned value is treated as an error and the test will fail.

```testo
wait js "return find_text('Hello world').match_color('blue', 'gray').size() == 1"
```

The example above waits for a text "Hello world" with blue charecters and gray background to appear on the screen. Such a string could represent, for example, a selected menu entry.

For more information about javascript-selections see [here](Javascript%20selectors.md).

**Using several checks together in the same action**

Checks may be combined together into whole select expressions with logical connectives and negations: `&&` (AND), `||` (OR) and `!`(NOT). Exressions also support nested expressions enclosed in parentheses.

**Examples**

```testo
wait "Hello world" && img "${IMG_DIR}/my_icon.png"
```

Wait for simultaious absense of the text "Hello world" and presence of the image, which path depends on the value of the `IMG_DIR` param.

```testo
# works if the param value "wait_timeout" is convertible to a time interval
wait !"Hello world" || js """
   return find_text("Menu entry")
      .match_color("${foreground_colour}", "gray")
      .size() == 1
""" timeout 10m interval "${wait_interval}"
```

Wait for either of two events:
1. Absense of the text `Hello world` on the screen.
2. Presence of the text `Menu entry` on the screen. `Menu entry` must have the grey background and the character color determined by the `foreground_colour` param value.

Check frequency is determined by the value of the `wait_interval` param. Maximum waiting time is 10 minutes.

## plug

The `plug` action allows you to attach various devices to a virtual machine. All the possible ways to use the `plug` actions are listed below.

### plug flash

> This action is not available for Hyper-V

Insert a virtual flash drive into a virtual machine.

```text
plug flash <flash_name>
```

**Arguments**:

- `flash_name` - Type: identifier or string. The name of the virtual flash drive to insert. The flash drive must be declared and not be inserted in any virtual machine. If the string type is used, the value inside the string must be convertible to an identifier. Inside the string [param referencing](Params.md#param-referencing) is available.

**Examples**:

```testo
  plug flash my_flash

  plug flash "my_flash"

  # works if param value "flash_name" is convertible to an identifier
  # and if the flash drive with such name is declared
  plug flash "${flash_name}"
```

> At the moment it is not allowed to have more than 1 flash drive plugged into a virtual machine at the same time.

> All plugged flash drives must be unplugged before the end of the test. It is not allowed to finish a test with plugged flash drives.

> Trying to plug an already plugged flash drive will result in an error.

### plug nic

Insert a Network Interface Card (NIC) into a virtual machine. The name of the NIC must correspond to a name specified in the `nic` attribute of the virtual machine declaration. The virtual machine must be powered off.

```text
plug nic <nic_name>
```

**Arguments**:

- `nic_name` - Type: identifier or string. The name of the NIC to insert. The NIC with this name must be declared in the virtual machine configuration. If the string type is used, the value inside the string must be convertible to an identifier. Inside the string [param referencing](Params.md#param-referencing) is available.

```testo
  plug nic internet_nic

  plug nic "internet_nic"

  # works if param value "nic_name" is convertible to an identifier
  # and if the NIC with the resulting name exists in the virtual machine configuration
  plug nic "${nic_name}"
```

> Plugging/Unplugging NICs requires that the virtual machine must be powered off.

> Trying to plug an already plugged NIC will result in an error.

### plug link

Plug a virtual link to the NIC. The name of the NIC must correspond to a name in the `nic` attribute of the virtual machine declaration.

```text
plug link <nic_name>
```

**Arguments**:

- `nic_name` - Type: identifier or string. The name of the NIC to plug the link into. The NIC with this name must be declared in the virtual machine configuration. If the string type is used, the value inside the string must be convertible to an identifier. Inside the string [param referencing](Params.md#param-referencing) is available.

> Trying to plug an already plugged link will result in an error.

### plug dvd

Insert the iso-image of a disk into the virtual DVD drive of a virtual machine.

```text
plug dvd <path_to_iso_file>
```

**Arguments**:

- `path_to_iso_file` - Type: string. The path to the iso-image. The specified iso-image must exist.

> Trying to plug an iso into the already occupied DVD-drive will result in an error.

### plug hostdev usb

> This action is not available for Hyper-V

Attach a Host-plugged USB device to the virtual machine.

```text
plug hostdev usb <usb_device_address>
```

**Arguments**:

- `usb_device_address` - Type: string. The USB address of the device to be plugged. The address must be represented as `"Bus_num-Device_num"`, where `Bus_num` and `Device_num` are decimal numbers (for instance, `"3-1"`). Inside the string [param referencing](Params.md#param-referencing) is available.

> An attempt to plug an already plugged USB device will result in an error.

> An USB device can't be plugged at more than one Virtual Machine at a time.

> A test that needs to create a hypervisor snapshot cannot finish while a Host USB device is still attached. Unplug Host USB devices before the end of such a test. If the test intentionally keeps the device attached through its end, use `snapshots: "never"` so no hypervisor restoration point is retained for that test.

> You can check the USB address for the device with the `lsusb` utulity (for instance).

> MOST IMPORTANT! Testo does not take snapshots and does not provide any guarantee about the integrity of plugged Host USB devices. Testo won't undo all the changes done to the USB device during tests! Use this action at your own risk!

## unplug

The `unplug` action allows you to detach various devices from a virtual machine. All the possible ways to use the `unplug` actions are listed below.

### unplug flash

> This action is not available for Hyper-V

Remove a virtual flash drive from a virtual machine.

```text
unplug flash <flash_name>
```

**Arguments**:

- `flash_name` - Type: identifier or string. The name of the virtual flash drive to remove. The flash drive must be declared and inserted into current virtual machine. If the string type is used, the value inside the string must be convertible to an identifier. Inside the string [param referencing](Params.md#param-referencing) is available.

> All plugged flash drives must be unplugged before the end of the test. It is not allowed to finish a test with plugged flash drives.

> Trying to unplug an already unplugged flash drive will result in an error.

### unplug nic

Remove a Network Interface Card (NIC) from a virtual machine. The name of the NIC must correspond to a name in the `nic` attribute of the virtual machine declaration. The virtual machine must be powered off.

```text
unplug nic <nic_name>
```

**Arguments**:

- `nic_name` - Type: identifier or string. The name of the NIC to detach. The NIC with this name must be declared in the virtual machine configuration. If the string type is used, the value inside the string must be convertible to an identifier. Inside the string [param referencing](Params.md#param-referencing) is available.

> Plugging/Unplugging NICs requires that a virtual machine must be turned off.

> Trying to unplug an already unplugged NIC will result in an error.

### unplug link

Unplug a virtual link from a NIC. The name of the NIC must correspond to a name in the `nic` attribute of the virtual machine declaration.

```text
unplug link <nic_name>
```

**Arguments**:

- `nic_name` - Type: identifier or string. The name of the NIC to unplug the link from. The NIC with this name must be declared in the virtual machine configuration. If the string type is used, the value inside the string must be convertible to an identifier. Inside the string [param referencing](Params.md#param-referencing) is available.

> Trying to unplug an already unplugged link will result in an error.

### unplug dvd

Remove the current iso-image from the DVD-drive of the Virtual Machine.

```text
unplug dvd
```

> Trying to remove the iso-image from an empty DVD-drive will result in an error.

### unplug hostdev usb

> This action is not available for Hyper-V

Detach a Host-plugged USB device from the virtual machine.

```text
unplug hostdev usb <usb_device_address>
```

**Arguments**:

- `usb_device_address` - Type: string. The USB address of the device to be unplugged. The address must be represented as `"Bus_num-Device_num"`, where `Bus_num` and `Device_num` are decimal numbers (for instance, `"3-1"`). Inside the string [param referencing](Params.md#param-referencing) is available.

> An attempt to unplug a not-plugged USB device will result in an error.

## exec

Execute the specified in the `script` script inside a virtual machine with the interpreter specified in `interpreter`. The `testo-guest-additions` agent must be installed on the virtual machine before calling this action. If the interpreter failed (exit code is not 0), then the current test fails with an error. Stdout and stderr from the `interpreter` are redirected to Testo stdout, therefore you can see the script processing in real time.

```text
exec <interpreter> <script> [timeout timeout_time_spec] [as user_spec] [expect output_regex] [with executor]
```

**Arguments**:

- `interpreter` - Type: identifier. The name of the interpreter to execute the script. At the moment the next values are allowed: `bash`, `cmd`, `python`, `python2` and `python3`. The interpreter must be installed and available inside the virtual machine OS.
- `script` - Type: string. The script to execute.
- `timeout_time_spec` - Type: time interval or string. Timeout for the script to execute. Default value: `10m`. If the string type is used, the value inside the string must be convertible to a time interval. Inside the string [param referencing](Params.md#param-referencing) is available. Default value can be changed with the `TESTO_EXEC_DEFAULT_TIMEOUT` param.
- `user_spec` - Type: string. User identity supplied to the executor selected by `with`. `as` by itself does not change the account used by guest additions. With `systemd-run`, the value is passed as `--uid`. With `pdp-exec`, `"user"` selects a user and `"user:level"` additionally selects a PDP level.
- `output_regex` - Type: string. A regular expression searched in the captured command output after the command exits successfully. If it does not match, the action fails. A non-zero command exit status fails the action before this check.
- `executor` - Type: identifier or string. `systemd-run` and `pdp-exec` wrap the command so that `as` can select another identity. Any non-`none` executor requires `as`. Other executor names are accepted but do not wrap the command.

Defaults for `as`, `expect`, and `with` can be changed with `TESTO_EXEC_DEFAULT_AS`, `TESTO_EXEC_DEFAULT_EXPECT`, and `TESTO_EXEC_DEFAULT_WITH`. These three options do not participate in the test cache checksum.

**Examples**:

```testo
exec bash "echo Hello world!"
exec cmd "echo Hello world!" timeout 5m
exec bash "id -un" as "live" with systemd-run
exec bash "echo READY" expect "READY"
exec bash "id" as "user:level" with pdp-exec

# works if the param value "python_timeout" is convertible to a time interval
exec python """
  print('Hello, world!')
""" timeout "${python_timeout}"
```

## copyto

Copies a file or a directory from the Host to a virtual machine. The `testo-guest-additions` agent must be installed on the virtual machine before calling this action.

```text
copyto <from> <to> [nocheck] [timeout timeout_time_spec]
```

**Arguments**:

- `from`- Type: string. Path to the file or directory on the Host. The path must exist.
- `to` - Type: string. **Full** destination path on the virtual machine.
- `nocheck` - Type: identifier with fixed value. The presence of this specifier disables the semantic checking of the file existence on the host. This way you can run tests with `copyto` actions even if the `from` file doesn't exist on the host at the moment of running. It is assumed that the file will be there at the actual moment of `copyto` execution.
- `timeout_time_spec` - Type: time interval or string. Timeout for copying to complete. Default value: `10m`. If the string type is used, the value inside the string must be convertible to a time interval. Inside the string [param referencing](Params.md#param-referencing) is available. Default value can be changed with the `TESTO_COPY_DEFAULT_TIMEOUT` param. See [here](Params.md#special-reserved-params) for more information.

> You must specify the full destination path in the `to` argument. For example, if you need to copy the file `/home/user/some_file.txt` on the virtual machine destination `/path/on/vm/some_file.txt` you should call `copyto` like this: `copyto /home/user/some_file.txt /path/on/vm/some_file.txt`. Copying directories falls under the same rules.

> Copying links is not allowed.

> You should keep in mind that with the `nocheck` specifier the `from` files' integrity is not included in the test cache. Which means that changing the `from` files won't lead to the test cache invalidation.

## copyfrom

Copies a file or a directory from a virtual machine to the Host. The `testo-guest-additions` agent must be installed on the virtual machine before calling this action.

```text
copyfrom <from> <to> [timeout timeout_time_spec]
```

**Arguments**:

- `from`- Type: string. Path to the file or directory on the virtual machine. The path must exist.
- `to` - Type: string. **Full** destination path on the Host.
- `timeout_time_spec` - Type: time interval or string. Timeout for copying to complete. Default value: `10m`. If the string type is used, the value inside the string must be convertible to a time interval. Inside the string [param referencing](Params.md#param-referencing) is available. Default value can be changed with the `TESTO_COPY_DEFAULT_TIMEOUT` param. See [here](Params.md#special-reserved-params) for more information.

> You must specify the full destination path in the `to` argument (see `copyto` action notes).

> Copying links is not allowed.

## remotefile

Attach a regular file from a running virtual machine to an Allure report. The `testo-guest-additions` agent must be installed on the virtual machine when the active report writer supports remote-file attachments.

```text
remotefile <absolute_guest_path> [sizelimit size_spec]
```

**Arguments**:

- `absolute_guest_path` - Type: string. Absolute path to a regular file inside the guest. Relative paths are rejected during semantic validation.
- `size_spec` - Type: memory size literal or string. Maximum file size accepted for the attachment. The default is `100Mb` and can be changed with `TESTO_REMOTE_FILES_MAX_SIZE`.

With the Allure report format Testo first asks Guest Additions for the regular file's size. Files within the limit are then copied from the guest and attached as `application/octet-stream`; oversized files are rejected before transfer, produce no attachment, and the test continues successfully. A missing path or a path that is not a regular file fails the action.

The interpreter treats `remotefile` as a no-op when the selected report writer does not support remote-file attachments, including `native_local`; in that case the guest path is not checked at runtime. The resolved path and effective size limit still participate in the test cache checksum.

**Examples**:

```testo
remotefile "/var/log/app.log"
remotefile "/tmp/result.bin" sizelimit 5Mb
remotefile "/tmp/result.bin" sizelimit "${REMOTE_FILE_LIMIT}"
```

## screenshot

Save the current screen state in a .png file.

```text
screenshot <destination_path>
```

**Agruments**:

- `destination_path` - Type: string. Destination path for the file storing the current screenshot.

> Virtual machine must be powered on at the time of calling this action.

> If the file already exists, it will be overwritten.

## abort

Abort the current test running with an error message. The test is considered failed.

```text
abort <error_message>
```

**Arguments**:

- `error_message` - Type: string. Abort (error) message.

## print

Prints a message to the Testo stdout.

```text
print <message>
```

**Arguments**:

- `message` - Type: string. Message to print.

## repl

Switches a virtual-machine action block to interactive mode. The interpreter requires `repl` to be attached to a controller; the old root-level `test { repl }` form is no longer accepted.

```testo
machine vm {
    # machine configuration
}

test my_new_test {
    vm {
        repl
    }
}
```

In interactive mode you can type actions (such as `type`, `wait`, `start`, or `sleep`) one by one and see the result immediately. Press Ctrl-C to leave interactive mode. On EOF or normal exit, Testo prints a normalized transcript of every action that parsed successfully, including actions whose runtime execution failed, so it can be copied back into a scenario.

When a test uses several running virtual machines, the REPL also accepts `vmswitch <machine>` to change the virtual-machine controller used by subsequent interactive actions:

```text
vmswitch vm2
```

`vmswitch` is a REPL-only control action. It is intentionally rejected by semantic validation when written directly in a normal `.testo` action block. The target must name a virtual machine known to the current program and must already be running. This behavior is useful while debugging a multi-VM test without introducing any scenario-only switching DSL.

## bug

Add a mention about the bug to the report. This action does not fail the test. It's used mainly in conjunction with JIRA or TFS.

```
bug <bug_id>
```

**Arguments**:

- bug_id  - Type: string. Bug to report about.
