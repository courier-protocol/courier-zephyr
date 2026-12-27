# Getting started

After the [quick start](../README.md#quick-start) you know that
your tools and the two repositories fit together. This page continues with a
board and then with an application of your own.

## The first board

Do the steps of [First device](https://github.com/courier-protocol/courier/blob/main/docs/first-device.md) in the courier
repository. They bring the sample `hello` to a board, start a server and a
gateway, and give the device its keys. The page also compares the boards. At the
end, the server shows the message of your device. Then come back here.

These steps use the nRF54L15 DK, because the samples support it. If you have
another board, read [Another board](#another-board) first.

## Build with your own tools

The container of the quick start contains all tools, and it is sufficient for the
samples. For daily work, an installation on your computer is faster. You need:

- west
- a Zephyr SDK, tested with 1.0.1
- Rust 1.89 or later, tested with 1.100.1
- libclang

The device code is in Rust, so Rust also needs the target of the chip:

```
rustup target add thumbv8m.main-none-eabihf
west build -b nrf54l15dk/nrf54l15/cpuapp courier-zephyr/samples/hello
```

## Your own application

The easiest start is a copy of `samples/hello`. An application needs three
things: the library, the Rust core of Courier and some options.

### The library

Give the address of this repository to west in the manifest of the application:

```yaml
manifest:
  projects:
    - name: courier-zephyr
      url: https://github.com/courier-protocol/courier-zephyr
      revision: v0.1.0
      import: true
```

The page of each [release](https://github.com/courier-protocol/courier-zephyr/releases)
gives the same entry with the commit hash.

`import: true` also loads the Zephyr revision with which the library is tested. If
the manifest has its own `zephyr` project, west uses that one.

You can also work without an entry in the manifest. Then pass the path to the
build: `-DZEPHYR_EXTRA_MODULES=<path to this repository>`.

### The Rust core

The core is not part of the library. The build looks for it in this order:

1. the CMake variable `COURIER_CORE_DIR`
2. the environment variable `COURIER_CORE_DIR`
3. the directory `courier` beside the library. The import of this repository
   loads it there.

Use the environment variable if you build the bootloader together with the
application. Zephyr has the tool sysbuild for this. It gives a CMake variable to
an image only if the variable has the name of the image as its prefix.

### The options

In `prj.conf` one option is sufficient for the start:

```
CONFIG_COURIER=y
```

It enables Bluetooth and sets its buffers. Add `CONFIG_SHELL=y` if you want to
do the provisioning at the console.

Now change `src/main.c`. [Concepts](concepts.md) explains the states and the life
of a message, and [API](api.md) lists the functions.

## With the nRF Connect SDK

The nRF Connect SDK of Nordic brings its own Zephyr revision. Do not load the
revision of this repository in addition. Use the way without a manifest entry, in
the workspace of the nRF Connect SDK:

```
export COURIER_CORE_DIR=<path to the courier repository>
west build -b <board> <your application> -- \
    -DZEPHYR_EXTRA_MODULES=<path to this repository>
```

The test on the Thingy:53 used the version 3.3.0, and the source code contains
adaptations for it. Another version was not tested. The exact commands of the
test are not recorded. The commands above come from the build files, and nobody
tried them in this form.

## Another board

The samples contain a configuration for the nRF54L15 DK and for the simulation.
For another board you add two files to the directory `boards/` of the
application. Zephyr finds them by their name, which is the name of the board with
`_` in place of `/`:

| File | Content |
|------|---------|
| `boards/<board>.conf` | Options for this board. Example: `samples/hello/boards/nrf54l15dk_nrf54l15_cpuapp.conf` |
| `boards/<board>.overlay` | Changes of the memory map. You need it only if the board has no free partition for Courier. |

Three questions decide what you write into them.

The first question is whether the processor has a floating point unit. The Rust
code and the C code must use the same rules for it. With `CONFIG_FPU=y`, the
build takes the Rust target that ends with `eabihf`, and without it the one that
ends with `eabi`. Install the target with `rustup target add`.

The second question is where Courier stores its keys and messages. It needs an
area of the permanent memory for itself, a *partition*. It uses the one with the
label `storage_partition`, or `courier_partition` if this exists. No other part
of the program may write there. If it did, Courier could lose the record of a
number that it already used. A second use of this number breaks the encryption.
Many applications already use `storage_partition` for the settings of Zephyr.
Then create a `courier_partition` in the overlay.
`tests/storage/settings.overlay` is an example.

The third question is whether the memory is sufficient. The sample `hello` needs
about 350 KB flash and 85 KB RAM on the nRF54L15.
[Limits](https://github.com/courier-protocol/courier/blob/main/docs/limits.md#chips-and-memory) has the values of other
samples and the list of processors.

To check the result, build and flash `hello` first. The console must show
`client unprovisioned`, which means that Bluetooth and the storage started. Then
do the provisioning. The key exchange is the first test of the radio and of the
stack size. Last, restart the device. It must show `client ready` without a new
provisioning, and this proves that the partition keeps its data.

[Porting](porting.md) has all requirements in a short form, also for the firmware
update. For a Thingy:53 the sample `dovecave` of the
[Dovecave SDK](https://github.com/dovecave-io/dovecave-zephyr-sdk/blob/main/README.md) has a configuration that ran
on this board.

## Problems

| Symptom | Cause |
|---------|-------|
| `the Rust core is not in ...` | The build does not find the courier repository with its Rust code. Look for `crates/courier-zephyr` in it, and set `COURIER_CORE_DIR`. |
| Two modules define the option `COURIER` | The courier repository is older than 2026-12-25. Before this date it contained a copy of this module. Update it. |
| `No such container` or `is not running` | The container of the quick start ended. Start it with `scripts/container.sh`. |
| State stays `connecting` | No gateway is near, or the server does not know the credential of the device |
| `use the same partition` | The settings of Zephyr and Courier share a partition. See [Another board](#another-board). |
| The second message takes a minute | A gateway connects to a device at most once per minute |
