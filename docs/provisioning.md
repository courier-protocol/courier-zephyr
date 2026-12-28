# Provisioning

A new device does not know for which server it encrypts, and no server knows the
device. Provisioning ends this. You do it once per device. The result is in the
storage partition and survives a restart and a firmware update.

Three pieces of data are necessary:

| Data | Origin | Goes to |
|------|--------|---------|
| Pair of keys of the device | The device creates it | The private key stays in the device |
| Credential of the device: public key and name | The device | The server |
| Name and credential of the server | The operator of the server | The device |

No command, no log line and no function of the library shows the private key. All
data that you copy is public. But it must be genuine. The server accepts each
device whose credential you enter. The device accepts only the server whose
credential you give it.

## One decision before you start

One day the server of a device can disappear, for example because its company
ends. A device can get a new server in this case only if it received a secret code
at its provisioning. The protocol calls this procedure the
[local claim](https://github.com/courier-protocol/courier/blob/main/spec.md#87-local-claim). You cannot add the code
later, because a second provisioning does not replace the identity.

The script below cannot create the code. If a device needs one, use the command
`courier provision <subject> claim` [in the shell](#in-the-shell) first. After
that, the script finds the identity and does the other steps. A tool that uses
the code does not exist yet, but the decision is permanent. Make it before the
production of a product. For a test you do not need the code.

## With the script

`scripts/provision.py` does the work over the serial port of the console. The
firmware needs `CONFIG_SHELL=y` for this.

1. Close all programs that use the serial port of the console. Install the
   library that the script needs:

   ```
   pip install pyserial
   ```

2. Get the name and the credential of the server from its operator. The test
   server prints both at its start, in the line `credential ...` and in the line
   after it.
3. Run the script:

   ```
   scripts/provision.py --port /dev/ttyACM1 --subject sensor-1 \
       --server iot.example.com --server-credential <hex or file>
   ```

   `--port` is the console. On the nRF54L15 DK it is the second of two ports, on
   Linux usually `/dev/ttyACM1`. `--subject` is the name of the device. The
   script prints a line for the server and writes the same data to
   `sensor-1.cred` and `sensor-1.json`.

4. Enter the line in the server. In the test server it looks like this:

   ```
   /device courier-registration:1:a2026873656e736f722d31...
   ```

If a gateway is near, the state of the device now changes to `ready`.

A second run of the script does not create a new identity. It prints the
existing credential again. This prevents that a mistake makes a device unknown
to its server.

To start again, erase the storage partition or the chip. For a chip of Nordic,
`nrfutil device recover` erases everything. Then flash the image and repeat the
steps. The device is a new one for the server, so enter its new line there.

## In the shell

The script uses these commands. You can also type them:

| Command | Effect |
|---------|--------|
| `courier provision <subject>` | Creates the identity and prints the line for the server |
| `courier credential` | Prints the line again |
| `courier bind <server name> <credential in hex> [<second credential in hex>]` | Sets the server, and the reserve key that it can change to |
| `courier status` | Shows identity, server and key exchange |
| `courier send 0 <path> <text>` | Sends a text |

`courier provision <subject> claim` also creates the code for the
[local claim](#one-decision-before-you-start). The device shows the code once and
stores only its hash. In contrast to all other data here, the code is a secret.
Do not write the output to a log file.

## In a program

A production line can work without a shell. Its program calls
`courier_identity_create()`, `courier_credential_get()` and `courier_bind()`
from `courier/courier.h`. The second argument of `courier_identity_create()`
receives the code for the local claim. With `NULL` the device gets no code.

## Before delivery

The console that helps you now also helps an attacker later. Everybody with
access to the shell can connect a device without a server to a server of their
choice. Everybody with access to the debug port can read the keys.

Therefore a device for the field needs a firmware without a shell and with a
locked debug port. The field variant of the sample `fw_update` of the
[Dovecave SDK](https://github.com/dovecave-io/dovecave-zephyr-sdk/blob/main/README.md) shows both. The lock was not
tested on hardware. The library has no lock for the
provisioning commands alone and no function that sets a device back to its
factory state.
