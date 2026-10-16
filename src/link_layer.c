// RCOM 2026/2027
//
// Link layer protocol implementation

#include "link_layer.h"
#include "serial_port.h"

#include <stdio.h>
#include <unistd.h>
#include <signal.h>
#include <stdlib.h>

// MISC
#define _POSIX_SOURCE 1 // POSIX compliant source
#define BUF_SIZE 256
#define FLAG 0x7E
#define A_TX 0x03
#define A_RX 0x01
#define C_SET 0x03
#define C_UA 0x07
#define FALSE 0
#define TRUE 1
#define ESC 0x7D
#define XOR_ESC 0x20
#define C_I0 0x00
#define C_I1 0x80
#define C_RR0 0xAA
#define C_RR1 0xAB
#define C_REJ0 0x54
#define C_REJ1 0x55

int alarmEnabled = FALSE;
int alarmCount = 0;

static LinkLayer ll;
static int ns = 0;
static int ns_expected = 0;


typedef enum{WAITING_FLAG1, WAITING_A, WAITING_C, WAITING_BCC, WAITING_FLAG2, READING_DATA} State;

void alarmHandler(int signal)
{
    alarmEnabled = FALSE;
    alarmCount++;

    printf("Alarm #%d received\n", alarmCount);
}

int sendSframe(unsigned char a, unsigned char c) {
    unsigned char bcc = a^c;

    unsigned char buffer[5];
    buffer[0] = FLAG;
    buffer[1] = a;
    buffer[2] = c;
    buffer[3] = bcc;
    buffer[4] = FLAG;

    int bytes = writeBytesSerialPort(buffer, 5);

    if (bytes != 5) {
        return -1;
    }

    printf("%d bytes written to serial port\n", bytes);

    return 0;
} 

int readSframe(unsigned char a, unsigned char c1, unsigned char c2)
{
    State estado = WAITING_FLAG1;
    unsigned char c = 0;

    while (alarmEnabled) {
        unsigned char byte;
        if (readByteSerialPort(&byte) <= 0) continue;

        printf("Byte received: 0x%02X\n", byte);

        if (estado == WAITING_FLAG1) {
            if (byte == FLAG) estado = WAITING_A;
        }
        else if (estado == WAITING_A) {
            if (byte == a) estado = WAITING_C;
            else if (byte == FLAG) { }
            else estado = WAITING_FLAG1;
        }
        else if (estado == WAITING_C) {
            if (byte == c1 || byte == c2) {
                c = byte;
                estado = WAITING_BCC;
            }
            else if (byte == FLAG) estado = WAITING_A;
            else estado = WAITING_FLAG1;
        }
        else if (estado == WAITING_BCC) {
            if (byte == (a ^ c)) estado = WAITING_FLAG2;
            else if (byte == FLAG) estado = WAITING_A;
            else estado = WAITING_FLAG1;
        }
        else if (estado == WAITING_FLAG2) {
            if (byte == FLAG) return c;
            else estado = WAITING_FLAG1;
        }
    }

    return -1;
}


////////////////////////////////////////////////
// LLOPEN
////////////////////////////////////////////////
int llOpenTx(LinkLayer llParameters)
{
    ll = llParameters;

    // Set alarm function handler.
    // Install the function signal to be automatically invoked when the timer expires,
    // invoking in its turn the user function alarmHandler
    struct sigaction act = {0};
    act.sa_handler = &alarmHandler;
    if (sigaction(SIGALRM, &act, NULL) == -1)
    {
        perror("sigaction");
        exit(1);
    }

    if (openSerialPort(llParameters.serialPort, llParameters.baudRate) < 0)
    {
        perror("openSerialPort");
        return -1;
    }

    printf("Serial port %s opened\n", llParameters.serialPort);

    volatile int STOP = FALSE;
    int tries = 0;

    while (tries < llParameters.nRetransmissions && STOP == FALSE)
    {


        if (sendSframe(A_TX, C_SET) != 0) {
            closeSerialPort();
            return -1;
        }
        

        alarmEnabled = TRUE;
        alarm(llParameters.timeout);

        if (readSframe(A_TX, C_UA, C_UA) >= 0) {
            STOP = TRUE;
            printf("UA received: connection established\n");
        }
        alarm(0);
        tries++;
    }

    if (STOP == FALSE){
        // Close serial port
        if (closeSerialPort() < 0)
        {
            perror("closeSerialPort");
            return -1;
        }

        printf("Serial port %s closed\n", llParameters.serialPort);
    
        return -1;
    }

    return 0;
}

int llOpenRx(LinkLayer llParameters)
{
    ll = llParameters;

    if (openSerialPort(llParameters.serialPort, llParameters.baudRate) < 0)
    {
        perror("openSerialPort");
        return -1;
    }

    printf("Serial port %s opened\n", llParameters.serialPort);

    alarmEnabled = TRUE;
    if (readSframe(A_TX, C_SET, C_SET) < 0) {
        closeSerialPort();
        return -1;
    }

    if (sendSframe(A_TX, C_UA) != 0) {
        closeSerialPort();
        return -1;
    }

    return 0;
}

////////////////////////////////////////////////
// LLSEND
////////////////////////////////////////////////
static int stuffByte(unsigned char *frame, int j, unsigned char byte)
{
    if (byte == FLAG || byte == ESC) {
        frame[j++] = ESC;
        frame[j++] = byte ^ XOR_ESC;
    }
    else {
        frame[j++] = byte;
    }
    return j;
}

int llSend(const unsigned char *buf, int bufSize)
{
    if (bufSize > MAX_PAYLOAD_SIZE) return -1;

    unsigned char frame[2 * MAX_PAYLOAD_SIZE + 7];
    unsigned char c = (ns == 0) ? C_I0 : C_I1;
    unsigned char bcc2 = 0;
    int j = 0;

    frame[j++] = FLAG;
    frame[j++] = A_TX;
    frame[j++] = c;
    frame[j++] = A_TX ^ c;

    for (int i = 0; i < bufSize; i++) {
        bcc2 ^= buf[i];
        j = stuffByte(frame, j, buf[i]);
    }

    j = stuffByte(frame, j, bcc2);
    frame[j++] = FLAG;

    unsigned char rrOk = (ns == 0) ? C_RR1 : C_RR0;
    unsigned char rej = (ns == 0) ? C_REJ0 : C_REJ1;
    int tries = 0;

    while (tries < ll.nRetransmissions) {
        if (writeBytesSerialPort(frame, j) != j) return -1;

        alarmEnabled = TRUE;
        alarm(ll.timeout);
        int resp = readSframe(A_TX, rrOk, rej);
        alarm(0);

        if (resp == rrOk) {
            ns = 1 - ns;
            return bufSize;
        }

        tries++;
    }

    return -1;
}

////////////////////////////////////////////////
// LLRECEIVE
////////////////////////////////////////////////
int llReceive(unsigned char *packet)
{
    int isStuffed = FALSE;
    unsigned char c = 0;
    int n = 0;
    State estado = WAITING_FLAG1;

    alarmEnabled = TRUE;

    while (alarmEnabled) {
        unsigned char byte;
        if (readByteSerialPort(&byte) <= 0) continue;

        if (estado == WAITING_FLAG1) {
            if (byte == FLAG) {
                n = 0;
                isStuffed = FALSE;
                estado = WAITING_A;
            }
        }
        else if (estado == WAITING_A) {
            if (byte == A_TX) estado = WAITING_C;
            else if (byte == FLAG) { }
            else estado = WAITING_FLAG1;
        }
        else if (estado == WAITING_C) {
            if (byte == C_I0 || byte == C_I1 || byte == C_SET) {
                c = byte;
                estado = WAITING_BCC;
            }
            else if (byte == FLAG) estado = WAITING_A;
            else estado = WAITING_FLAG1;
        }
        else if (estado == WAITING_BCC) {
            if (byte == (A_TX ^ c)) {
                if (c == C_SET) estado = WAITING_FLAG2;
                else estado = READING_DATA;
            }
            else if (byte == FLAG) estado = WAITING_A;
            else estado = WAITING_FLAG1;
        }
        else if (estado == WAITING_FLAG2) {
            if (byte == FLAG) {
                if (sendSframe(A_TX, C_UA) != 0) return -1;
            }
            estado = WAITING_FLAG1;
        }
        else if (estado == READING_DATA) {
            if (isStuffed) {
                if (n > MAX_PAYLOAD_SIZE) { estado = WAITING_FLAG1; continue; }
                packet[n++] = byte ^ XOR_ESC;
                isStuffed = FALSE;
            }
            else if (byte == ESC) {
                isStuffed = TRUE;
            }
            else if (byte == FLAG) {
                if (n == 0) {
                    isStuffed = FALSE;
                    estado = WAITING_A;
                    continue;
                }

                int nsFrame = (c == C_I1) ? 1 : 0;

                if (nsFrame == ns_expected) {
                    unsigned char bcc2 = 0;
                    for (int i = 0; i < n - 1; i++) bcc2 ^= packet[i];

                    if (bcc2 == packet[n - 1]) {
                        ns_expected = 1 - ns_expected;
                        unsigned char rr = (ns_expected == 0) ? C_RR0 : C_RR1;
                        if (sendSframe(A_TX, rr) != 0) return -1;
                        return n - 1;
                    }

                    unsigned char rej = (ns_expected == 0) ? C_REJ0 : C_REJ1;
                    if (sendSframe(A_TX, rej) != 0) return -1;
                }
                else {
                    unsigned char rr = (ns_expected == 0) ? C_RR0 : C_RR1;
                    if (sendSframe(A_TX, rr) != 0) return -1;
                }

                estado = WAITING_FLAG1;
            }
            else {
                if (n > MAX_PAYLOAD_SIZE) { estado = WAITING_FLAG1; continue; }
                packet[n++] = byte;
            }
        }
    }

    return -1;
}

////////////////////////////////////////////////
// LLCLOSE
////////////////////////////////////////////////
int llCloseTx()
{
    // TODO: Implement this function

    return 0;
}

int llCloseRx()
{
    // TODO: Implement this function

    return 0;
}
