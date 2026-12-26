# Security and limits

State: 2026-12-25. Read this page before you connect a device that matters.

The protocol protects a message on its way from the device to the server. The
page [Security](https://github.com/courier-protocol/courier/blob/main/docs/security.md) of the courier repository
describes this part. This page is about the device itself: its keys and its
memory. It starts with the limit that concerns
everything. The [Dovecave SDK](https://github.com/dovecave-io/dovecave-zephyr-sdk/blob/main/docs/security.md) has a
page for crash reports and for the installation of an update.

## Not reviewed

The protocol and this implementation have no cryptographic review. Do not use
them in a product.

The Rust crate `crypto-bigint` 0.5.5 also has the open advisory
RUSTSEC-2026-0387. No compatible version with a correction exists.

## What the protocol protects

| Attacker | Result |
|----------|--------|
| Reads or changes the radio, or operates a gateway | Cannot read, forge or repeat a message. Can delay and drop it. |
| Delays a request | The freshness of the resource limits the delay |
| Offers an old or a changed firmware release | The library refuses it. This needs a device management that installs updates. |
| Has the debug port or the shell | Not protected in the developer build |

A gateway sees the size and the time of messages, and which server a device
uses.

The last row of the table is the important one for a device in the field,
because it leads to the keys.

## Keys in the device

The private key, the common keys and the records of the application are in the
flash memory without encryption. A person who can read this memory can copy the
device. The library does not support the protected storage of the chips (KMU, TF-M)
or a secure element, a separate chip for keys.

The storage only adds data and erases a sector later. A deleted key therefore
stays readable until then.

The debug port is the easiest way to the memory. This library does not lock it.

Images for `native_sim`, the simulation, use the random numbers of the computer.
They are only for tests.

## What was tested

The tests run in the simulation `native_sim` and, for a Cortex-M33 processor, in
the emulator QEMU.

One device ran over real Bluetooth: a Thingy:53 (nRF5340) with the nRF Connect
SDK 3.3.0. Messages, commands and a signed update worked. At this time the
library and the Dovecave SDK were one repository. The divided code did not run on
hardware.

These points were not tested:

- anything on an nRF54L15
- the wear of the memory and the use of energy

## Functions that do not exist

- a function that sets the device back to its factory state
- a lock of the provisioning commands
- a transfer of large data for the application. Only the firmware update uses
  it.

## Report a vulnerability

Do not write the details into a public issue. The project has not published an
address for private reports yet. Ask the maintainers for one first, and do not
mention the problem itself in this question.
