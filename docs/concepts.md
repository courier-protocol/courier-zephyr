# Concepts

This page explains what an application must know about Courier. It shows which
states the client has and what happens to a message. Then it explains why a
request of the server needs an age limit. The journey of a message through all parts is on
[its own page](https://github.com/courier-protocol/courier/blob/main/docs/journey.md) in the courier repository.

## Three parts

A device has Bluetooth but no internet connection. Therefore a second computer
must carry its messages:

| Part | Task |
|------|------|
| Device | Stores messages, encrypts them for its server and calls for a gateway |
| Gateway | Finds devices, connects to them and forwards the encrypted messages. It has no keys. |
| Server | Decrypts the messages of its devices, answers them and sends requests |

A device has one server but no fixed gateway. Each gateway that can reach the
server can serve the device, also a gateway that moves. For the application this
means that it does not search for a gateway and does not select one. The
*client*, the part of the library with which the application works, does this.

## States of the client

Before the device can encrypt a message, it needs two things. It needs an
identity, which is a pair of keys that the device creates itself. And it needs a
server with its public key. The step that gives both to the device is
[provisioning](provisioning.md).

Then the device and the server create common keys in a key exchange. This needs
a gateway that is online, or several contacts with gateways that are not. The
states show how far the device is:

| State | Meaning |
|-------|---------|
| `STOPPED` | `courier_client_start()` did not run, or it failed |
| `UNPROVISIONED` | The device has no identity or no server |
| `CONNECTING` | The key exchange is not complete |
| `READY` | Common keys exist |

`READY` does not mean that a gateway is near. The common keys survive a restart,
so the state stays `READY` also without a gateway for days.

## A message to the server

Each message has a *path*, for example `temp`. It tells the server what the
content is about. The answer of the server has a code. 2.04 is a success, and a
code that starts with 4 or 5 is an error. `courier_result_ok()` checks this for you.

Because the gateway can be absent, sending has two moments.
`courier_client_send()` returns when the message is in non-volatile memory. The
result callback, a function of your application, gets the answer later.

Between these moments the message waits for a gateway. It can also wait inside a
gateway that is offline. Without an answer it expires after 72 hours, or earlier
if the application says so. The sample [telemetry](../samples/telemetry), for
example, selects 24 hours. The callback then gets `-ETIMEDOUT`. The device can
hold 8 messages. If the queue is full, the send function returns `-ENOSPC`. No
option increases these two limits. If gateways are rare, the application must
[keep the values itself](https://github.com/courier-protocol/courier/blob/main/docs/limits.md#when-gateways-are-rare).

A restart has one more effect. The messages survive it, and the device still
delivers them. But the device does not store which callback belongs to a message.
After a restart, your application thus never learns the result of an older
message. The result is only a line in the log. If the application must know it,
send the value again and give it a number, so that the server recognizes it.

The device offers a message again until it gets the answer. The server can thus
receive a message more than once, but it executes it only once, because it
recognizes the copy. One case stays open: an expired message may have reached
the server, and only its answer was lost.

## A request of the server

The server can also start. It sends a request to a path of the device, for
example `GET interval` to read a setting or `PUT interval` to change it. The
application defines a *resource* for this with `COURIER_RESOURCE_DEFINE`. A
resource is a path on the device together with the function that executes the
request.

The device executes a request at most once, also if the power fails during the
execution. A server has at most 4 open requests for a device.

A gateway can hold a request back and deliver it hours later. For a setting this
is often harmless, but not for a command that opens a lock. Therefore each
resource has a *freshness*, the largest permitted age. The device first sends a
random value to the server, and the server repeats the request with it. Some
guides call this value a *challenge*. The device measures the time between these two moments. It executes the request only
if the repetition arrives within the freshness.

The server can send its first request only after the first message of the
device. This message completes the key exchange on the side of the server. A
device that only receives therefore sends one message after the first `READY`.
The sample [command](../samples/command) does this.

## Time

A gateway connects to the same device at most once per minute, except for a new
request of the server. The server also has to learn that a gateway hears the
device. How often a gateway reports this is a setting of the server. The default
of the library is 15 minutes, and the test server uses 60 seconds.

Courier therefore suits measured values, settings and commands that can wait for
minutes. It does not suit control loops.

The protocol is in [`spec.md`](https://github.com/courier-protocol/courier/blob/main/spec.md) of the courier repository.
