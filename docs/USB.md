# Android Auto over a USB cable

**Experimental.** Android Auto stays wireless by default. The cable is a solution for a phone that cannot do wireless
Android Auto, or when the car's Wi-Fi lags. Where the tests stand is in the
[changelog](../CHANGELOG.md).

With the cable, the picture, the controls, the microphone, the GPS and the guidance go through USB. **The sound stays on
the car's Bluetooth**, as with wireless: the phone must therefore stay paired with the car.

## Choosing the cable or wireless

In iDrive's Android Auto menu, tick **USB cable instead of wireless**, then plug the phone into a USB socket of the car
with a data cable. The first time, the phone asks to allow Android Auto.
Unticking the box goes back to wireless.

- If Android Auto is running when the box changes, it stops then starts again by itself in the new mode, in about
  ten seconds.
- **Nothing is guessed:** plugging or unplugging a cable never changes the mode. A phone put on charge by a
  passenger therefore does not take the place of yours as long as the box is not ticked.
- In USB mode, the service touches neither the car's Bluetooth nor its Wi-Fi.

The box creates or removes the file `/var/local/data/AA/usb`. Over SSH on the unit
([installation](INSTALLATION.md#1-copy-the-archive-to-the-car)), with Android Auto stopped from its menu, it is the
same as:

```sh
touch /var/local/data/AA/usb   # USB cable
rm /var/local/data/AA/usb      # wireless
```

The file is read at each start of Android Auto and holds until it stops.

## What the service does

1. It reads in the system (`/sys/bus/usb/devices`) what is plugged in, without sending anything.
2. It only addresses a device that looks like an Android phone (photo transfer or manufacturer's
   interface). USB sticks, keyboards, hubs, Apple devices and whatever is soldered in the unit
   never receive anything.
3. It asks it to switch to accessory mode, the mode Android Auto uses over a cable
   ([AOA protocol](https://source.android.com/docs/core/interaction/accessories/aoa): requests 51, 52 and 53). A
   device that rejects the first request is left alone; a timeout or incomplete reply is retried up to three times.
4. The phone comes back as an accessory on the same socket: the service takes its interface and runs the Android Auto
   session through it, the same as over wireless. A phone that accepts the request without ever coming back as an
   accessory is asked five times at most, then left alone until it is plugged in again.

The service never takes a USB interface from a driver or a BMW program. When the phone is in accessory mode but the
service cannot use it (left that way after a *Stop Android Auto*, or held by a program of the car), it resets the
phone, and only the phone: this amounts to unplugging it and plugging it back in. It then asks it again, three times at
most, then leaves it alone until it is plugged in again. When a program of the car held it each time, as its own USB
service does after a drop, the service tries again 30 seconds later instead, four times at most. On *Stop Android Auto*,
the phone is taken out of accessory mode the same way.

## Limiting to one socket

If another device of the car were ever asked by mistake, write the name of the only socket to watch in the file. The
name is read with the phone plugged in:

```sh
grep -l . /sys/bus/usb/devices/*/product 2>/dev/null   # one line per device: .../3-1/product
cat /sys/bus/usb/devices/3-1/product                    # the phone's name
echo 3-1 > /var/local/data/AA/usb
```

A file that holds anything other than a socket name prevents the start: the service does not guess. Unticking the
menu's box removes the file, socket name included: it must be written again afterwards.

## Troubleshooting

| Symptom | What to do |
|---|---|
| Nothing happens when plugging in | A data cable, not a charge-only one. On the phone, choose "File transfer" in the USB notification, then plug in again. |
| The phone shows Android Auto but iDrive does not | Unplug, wait 10 seconds, plug in again. |
| No sound | The sound goes through Bluetooth: check that the phone is connected to the car. |
| Android Auto drops and comes back, again and again | The phone leaves the car's USB bus: most often the cable, the phone's port or the power. Try a short cable made for data, straight into the car, clean the phone's port, and turn *Apps* off for the phone in the car's settings for connected devices. The service log says how it left: `[UsbBridge] ended: phone unplugged`, or the USB error, as in `read failed (Protocol error)`, then what the kernel said of the socket, as in `the kernel: "hub 3-0:1.0: port 1 disabled by hub (EMI?), re-enabling..."` |
| Still nothing | Turn the logs on ([maintenance](MAINTENANCE.md)), reproduce, and attach the service log to an issue: the `[UsbLoop]` and `[UsbBridge]` lines say what was seen on the sockets. |
