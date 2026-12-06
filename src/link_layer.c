// RCOM 2026/2027
//
// Link layer protocol implementation

#include "link_layer.h"
#include "serial_port.h"

#include <stdio.h>
#include <unistd.h>
#include <signal.h>
#include <stdlib.h>
#include <time.h>

// MISC
#define FLAG 0x7E
#define A_TX 0x03
#define A_RX 0x01
#define C_SET 0x03
#define C_UA 0x07
#define ESC 0x7D
#define XOR_ESC 0x20
#define C_I0 0x00
#define C_I1 0x80
#define C_RR0 0xAA
#define C_RR1 0xAB
#define C_REJ0 0x54
#define C_REJ1 0x55
#define C_DISC 0x0B

int alarmEnabled = FALSE;
int alarmCount = 0;

static LinkLayer ll;
static int ns = 0;
static int ns_expected = 0;

static int framesSent = 0;
static int retransmissions = 0;
static int rejReceived = 0;
static int framesAccepted = 0;
static int rejSent = 0;
static int duplicates = 0;
static long packetBytes = 0;
static struct timespec startTime;

static double elapsedSeconds() {
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (now.tv_sec - startTime.tv_sec) + (now.tv_nsec - startTime.tv_nsec) / 1e9;
}


typedef enum{WAITING_FLAG1, WAITING_A, WAITING_C, WAITING_BCC, WAITING_FLAG2, READING_DATA} State;

void alarmHandler(int signal)
{
    alarmEnabled = FALSE;
    alarmCount++;

    printf("Alarm #%d received\n", alarmCount);
}

static const char *frameName(unsigned char c) {
    if(c == C_SET) return "SET";
    else if(c == C_UA) return "UA";
    else if(c == C_DISC) return "DISC";
    else if(c == C_RR0) return "RR0";
    else if(c == C_RR1) return "RR1";
    else if(c == C_REJ0) return "REJ0";
    else if(c == C_REJ1) return "REJ1";
    else if(c == C_I0) return "I(0)";
    else if(c == C_I1) return "I(1)";
    return "?";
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

    printf("  --> %s\n", frameName(c));

    return 0;
} 

int readSframe(unsigned char a, unsigned char c1, unsigned char c2)
{
    State estado = WAITING_FLAG1;
    unsigned char c = 0;

    while (alarmEnabled) {
        unsigned char byte;
        if (readByteSerialPort(&byte) <= 0) continue;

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
            if (byte == FLAG) {
                printf("  <-- %s\n", frameName(c));
                return c;
            }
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

    while (tries <= llParameters.nRetransmissions && STOP == FALSE)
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

    clock_gettime(CLOCK_MONOTONIC, &startTime);
    return 0;
}

int llOpenRx(LinkLayer llParameters)
{
    ll = llParameters;

    struct sigaction act = {0};
    act.sa_handler = &alarmHandler;
    if(sigaction(SIGALRM, &act, NULL) == -1) {
        perror("sigaction");
        exit(1);
    }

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

    clock_gettime(CLOCK_MONOTONIC, &startTime);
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

    while (tries <= ll.nRetransmissions) {
        if (writeBytesSerialPort(frame, j) != j) return -1;
        printf("  --> %s  %d packet bytes%s\n", frameName(c), bufSize, tries > 0 ? "  (retransmission)" : "");
        framesSent++;
        if(tries > 0) retransmissions++;

        alarmEnabled = TRUE;
        alarm(ll.timeout);
        int resp = readSframe(A_TX, rrOk, rej);
        alarm(0);

        if (resp == rrOk) {
            ns = 1 - ns;
            packetBytes += bufSize;
            return bufSize;
        }
        if(resp == rej) rejReceived++;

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
    alarm(ll.timeout * (ll.nRetransmissions + 2));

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
                printf("  <-- SET (repeated)\n");
                if (sendSframe(A_TX, C_UA) != 0) {
                    alarm(0);
                    return -1;
                }
                alarm(ll.timeout * (ll.nRetransmissions + 2));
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
                        printf("  <-- %s  %d packet bytes\n", frameName(c), n - 1);
                        framesAccepted++;
                        packetBytes += n - 1;
                        ns_expected = 1 - ns_expected;
                        unsigned char rr = (ns_expected == 0) ? C_RR0 : C_RR1;
                        alarm(0);
                        if (sendSframe(A_TX, rr) != 0) return -1;
                        return n - 1;
                    }

                    printf("  <-- %s  BCC2 error\n", frameName(c));
                    rejSent++;
                    unsigned char rej = (ns_expected == 0) ? C_REJ0 : C_REJ1;
                    if (sendSframe(A_TX, rej) != 0) {
                        alarm(0);
                        return -1;
                    }
                }
                
                else {
                    printf("  <-- %s  duplicate, not delivered\n", frameName(c));
                    duplicates++;
                    unsigned char rr = (ns_expected == 0) ? C_RR0 : C_RR1;
                    if (sendSframe(A_TX, rr) != 0) {
                        alarm(0);
                        return -1;
                    }
                }

                alarm(ll.timeout * (ll.nRetransmissions + 2));
                estado = WAITING_FLAG1;
            }
            else {
                if (n > MAX_PAYLOAD_SIZE) { estado = WAITING_FLAG1; continue; }
                packet[n++] = byte;
            }
        }
    }

    printf("No frames from transmitter\n");
    return -1;
}

////////////////////////////////////////////////
// LLCLOSE
////////////////////////////////////////////////
static int readDiscRx() {
    State estado = WAITING_FLAG1;
    unsigned char c = 0;

    while(alarmEnabled) {
        unsigned char byte;
        if(readByteSerialPort(&byte) <= 0) continue;

        if(estado == WAITING_FLAG1) {
            if(byte == FLAG) estado = WAITING_A;
        }
        else if(estado == WAITING_A) {
            if(byte == A_TX) estado = WAITING_C;
            else if(byte == FLAG) { }
            else estado = WAITING_FLAG1;
        }
        else if(estado == WAITING_C) {
            if(byte == C_DISC || byte == C_I0 || byte == C_I1) {
                c = byte;
                estado = WAITING_BCC;
            }
            else if(byte == FLAG) estado = WAITING_A;
            else estado = WAITING_FLAG1;
        }
        else if(estado == WAITING_BCC) {
            if(byte == (A_TX ^ c)) {
                if(c == C_DISC) estado = WAITING_FLAG2;
                else estado = READING_DATA;
            }
            else if(byte == FLAG) estado = WAITING_A;
            else estado = WAITING_FLAG1;
        }
        else if(estado == WAITING_FLAG2) {
            if(byte == FLAG) {
                printf("  <-- DISC\n");
                return 0;
            }
            estado = WAITING_FLAG1;
        }
        else if(estado == READING_DATA) {
            if(byte == FLAG) {
                printf("  <-- %s  duplicate, not delivered\n", frameName(c));
                duplicates++;
                unsigned char rr = (ns_expected == 0) ? C_RR0 : C_RR1;
                if(sendSframe(A_TX, rr) != 0) return -1;
                alarm(ll.timeout * (ll.nRetransmissions + 2));
                estado = WAITING_FLAG1;
            }
        }
    }

    return -1;
}

int llCloseTx()
{
    double totalTime = elapsedSeconds();
    int tries = 0;
    int discReceived = FALSE;

    while(tries <= ll.nRetransmissions && !discReceived) {
        if (sendSframe(A_TX, C_DISC) != 0) break;

        alarmEnabled = TRUE;
        alarm(ll.timeout);
        if(readSframe(A_RX, C_DISC, C_DISC) >= 0) discReceived = TRUE;
        alarm(0);
        tries++;
    }

    if(discReceived) {
        sendSframe(A_RX, C_UA);
        sleep(1);
    }
    else{
        printf("No DISC from receiver\n");
    }

    printf("\n--- Statistics (TX) ---\n");
    printf("I frames sent:      %d\n", framesSent);
    printf("Retransmissions:    %d\n", retransmissions);
    printf("Timeouts:           %d\n", alarmCount);
    printf("REJ received:       %d\n", rejReceived);
    printf("Packet bytes sent:  %ld\n", packetBytes);
    printf("Transfer time:      %.2f s\n", totalTime);

    if(closeSerialPort() < 0) return -1;
    return discReceived ? 0 : -1;
}

int llCloseRx()
{
    double totalTime = elapsedSeconds();

    alarmEnabled = TRUE;
    alarm(ll.timeout * (ll.nRetransmissions + 2));
    int discReceived = readDiscRx() >= 0;
    alarm(0);

    int uaReceived = FALSE;
    int tries = 0;

    while(discReceived && tries <= ll.nRetransmissions && !uaReceived) {
        if(sendSframe(A_RX, C_DISC) != 0) break;

        alarmEnabled = TRUE;
        alarm(ll.timeout);
        if(readSframe(A_RX, C_UA, C_UA) >= 0) uaReceived = TRUE;
        alarm(0);
        tries++;
    }

    if(!discReceived) printf("No DISC received from transmitter\n");
    else if(!uaReceived) printf("No UA received from transmitter\n");

    printf("\n--- Statistics (RX) ---\n");
    printf("I frames accepted:      %d\n", framesAccepted);
    printf("REJ sent:               %d\n", rejSent);
    printf("Duplicates discarded:   %d\n", duplicates);
    printf("Packet bytes received:  %ld\n", packetBytes);
    printf("Transfer time:          %.2f s\n", totalTime);

    if(closeSerialPort() < 0) return -1;
    
    return uaReceived ? 0 : -1;
}
