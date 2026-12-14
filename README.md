# RCOM Lab 1: Serial Port Data Link Protocol

A reliable file transfer between two computers over an RS-232 serial cable, written in C. The data link layer is a Stop-and-Wait protocol with framing, byte stuffing, error detection and retransmissions, and an application layer on top of it splits a file into packets and rebuilds it on the other side. Done for the Computer Networks course (RCOM, L.EIC) at FEUP, 2026/27.

```
   transmitter                                        receiver
 ┌──────────────┐                                ┌──────────────┐
 │ application  │  START, DATA ... DATA, END     │ application  │
 ├──────────────┤                                ├──────────────┤
 │  link layer  │  I0, I1, I0 ...  ──────────▶   │  link layer  │
 │              │  ◀──────────  RR / REJ         │              │
 ├──────────────┤                                ├──────────────┤
 │ serial port  │ ══════════ RS-232 ═══════════  │ serial port  │
 └──────────────┘                                └──────────────┘
```

## Project structure

```
.
├── src/
│   ├── link_layer.c/.h         data link protocol (llOpen, llSend, llReceive, llClose)
│   ├── application_layer.c/.h  file split into START / DATA / END packets
│   ├── serial_port.c/.h        serial port setup (termios)
│   └── main.c                  entry point: port, baud rate, tx/rx, file
├── cable/cable.c               virtual cable simulator (capacity, delay, noise)
├── examples/alarmsigaction.c   first class exercise: timeouts with sigaction
├── penguin.gif                 sample file to transfer
└── Makefile
```

## The protocol

### Frames

Every frame starts and ends with the flag `0x7E`.

```
Supervision (S/U):  | F | A | C | BCC1 | F |
Information (I):    | F | A | C | BCC1 | D1 ... Dn | BCC2 | F |
```

`BCC1` is `A XOR C` and protects the header. `BCC2` is the XOR of all the data bytes. Whenever `0x7E` or `0x7D` shows up inside a frame, it is sent as `0x7D` followed by the byte XOR `0x20` (byte stuffing), so the receiver never mistakes data for a flag.

| Frame | C field | Meaning |
|---|---|---|
| SET | `0x03` | open the connection |
| UA | `0x07` | acknowledge SET or DISC |
| I0 / I1 | `0x00` / `0x80` | data frame with sequence number 0 or 1 |
| RR0 / RR1 | `0xAA` / `0xAB` | frame received, send the next one |
| REJ0 / REJ1 | `0x54` / `0x55` | data corrupted, send it again |
| DISC | `0x0B` | close the connection |

### How it behaves

- **Stop-and-Wait, modulo 2:** the transmitter only sends a new I-frame after the previous one is acknowledged.
- **Errors in the data** (`BCC2` wrong on a new frame): the receiver answers REJ and the frame is resent right away.
- **Errors in the header:** the receiver drops the frame and the transmitter resends it when the 4 s timer (`alarm` + `sigaction`) runs out.
- **Duplicates:** a repeated frame is acknowledged again but not passed up to the application.
- **Limits:** each frame is sent at most 4 times. Without a receiver, the transmitter gives up after 4 connection attempts.
- **Statistics** at the end of each run: I-frames sent, retransmissions, timeouts, REJs and transfer time on the transmitter, accepted frames, REJs and duplicates on the receiver.

### Application layer

The file goes in `DATA` packets with a 3-byte header and up to 997 bytes of the file each. A `START` packet before them and an `END` packet after them carry the file name and size (TLV fields), so the receiver can check it got everything. `penguin.gif` (10 968 B) becomes 14 I-frames: START, 12 DATA and END.

## Build and run

Needs `gcc`, `make` and `socat` (for the virtual cable).

```bash
make                 # builds bin/main and bin/cable

make run_cable       # terminal 1: virtual cable between /tmp/ttyS10 and /tmp/ttyS11
make run_rx          # terminal 2: receiver
make run_tx          # terminal 3: transmitter

make check_files     # diff penguin.gif against penguin-received.gif
```

Or by hand:

```bash
./bin/main /tmp/ttyS11 9600 rx penguin-received.gif
./bin/main /tmp/ttyS10 9600 tx penguin.gif
```

While a transfer is running, the cable program can disconnect the line or add noise, and the file should still arrive intact. On real hardware, swap `/tmp/ttyS1x` for `/dev/ttyS0`.

## Efficiency study

We measured the efficiency S (useful bit rate over capacity) on the simulated cable, changing one variable at a time, and compared it with the Stop-and-Wait formula from the lectures.

| Condition | Measured S |
|---|---|
| No delay, no errors, 4800 to 115 200 baud | about 0.778 |
| 1 s propagation delay | 0.230 |
| Bit error rate of 10⁻⁴ | 0.319 |

At 2400 baud one I-frame takes about 4.2 s to send, longer than the 4 s timer, so every frame timed out and the transfer never finished. The theoretical formula follows the measurements but always comes out higher (up to 21.5% with no errors), and it does not predict the loss of efficiency with small frames when there is no delay.

The full report, with the methodology, figures and the table of measurements with errors, is in [docs/report.pdf](docs/report.pdf). It is an English translation of the original, which was written and submitted in European Portuguese.

## Authors

Eduardo Santos and Tiago Rocha, class 16, RCOM 2026/27 (FEUP). The `cable.c` simulator, the `Makefile` and the skeleton of the source files were provided by the course.
