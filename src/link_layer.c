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

int alarmEnabled = FALSE;
int alarmCount = 0;


typedef enum{WAITING_FLAG1, WAITING_A, WAITING_C, WAITING_BCC, WAITING_FLAG2} State;

void alarmHandler(int signal)
{
    alarmEnabled = FALSE;
    alarmCount++;

    printf("Alarm #%d received\n", alarmCount);
}

////////////////////////////////////////////////
// LLOPEN
////////////////////////////////////////////////
int llOpenTx(LinkLayer llParameters)
{
    // ----------------------------------------------------
    // This example code shows how to open the serial port and send a string.
    // TODO: Adapt and extend this code according to the specifications of the project.
    // ----------------------------------------------------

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

    // Create string to send
    unsigned char buf[5];

    buf[0] = FLAG;
    buf[1] = A_TX; 
    buf[2] = C_SET;
    buf[3] = (A_TX ^ C_SET);
    buf[4] = FLAG; 

    // In non-canonical mode, '\n' does not end the writing.
    // Test this condition by placing a '\n' in the middle of the buffer.
    // The whole buffer must be sent even with the '\n'.
    //buf[5] = '\n';

    volatile int STOP = FALSE;
    unsigned char a, c;
    int tries = 0;

    while (tries < llParameters.nRetransmissions && STOP == FALSE)
    {

        State estado = WAITING_FLAG1;

        int bytes = writeBytesSerialPort(buf, 5);
        printf("%d bytes written to serial port\n", bytes);


        alarmEnabled = TRUE;
        alarm(llParameters.timeout);

        while(alarmEnabled && STOP == FALSE) {

            unsigned char byte;
            int nRead = readByteSerialPort(&byte);
            if (nRead <= 0) continue;

            printf("Byte received: 0x%02X\n", byte);

            if (estado == WAITING_FLAG1) {
                if (byte == FLAG) {
                    estado = WAITING_A;
                }
            }
            else if (estado == WAITING_A) {
                if (byte == A_TX) {
                    estado = WAITING_C;
                    a = byte;
                }
                else if (byte == FLAG) {
                }
                else {
                    estado = WAITING_FLAG1;
                }
            }
            else if (estado == WAITING_C) {
                if (byte == C_UA) {
                    estado = WAITING_BCC;
                    c = byte;
                }
                else if (byte == FLAG) {
                    estado = WAITING_A;
                }
                else {
                    estado = WAITING_FLAG1;
                }
            }
            else if (estado == WAITING_BCC) {
                if (byte == (a ^ c)) {
                    estado = WAITING_FLAG2;
                }
                else if (byte == FLAG) {
                    estado = WAITING_A;
                }
                else {
                    estado = WAITING_FLAG1;
                }
            }
            else if (estado == WAITING_FLAG2) {
                if (byte == FLAG) {
                    STOP = TRUE;
                    printf("UA received: connection established\n"); 
                }
                else {
                    estado = WAITING_FLAG1;
                }
            }
        }
        alarm(0);
        tries++;

    }
    // Wait until all bytes have been written to the serial port
    sleep(1);

    // Close serial port
    if (closeSerialPort() < 0)
    {
        perror("closeSerialPort");
        return -1;
    }

    printf("Serial port %s closed\n", llParameters.serialPort);

    if (STOP == FALSE) return -1;

    return 0;
}

int llOpenRx(LinkLayer llParameters)
{
    // ----------------------------------------------------
    // This example code shows how to open the serial port and receive a string.
    // TODO: Adapt and extend this code according to the specifications of the project.
    // ----------------------------------------------------

    if (openSerialPort(llParameters.serialPort, llParameters.baudRate) < 0)
    {
        perror("openSerialPort");
        return -1;
    }

    printf("Serial port %s opened\n", llParameters.serialPort);

    // Read from serial port until the 'z' char is received.

    // NOTE: This while() cycle is a simple example showing how to read from the serial port.
    // It must be changed in order to respect the specifications of the protocol indicated in the Lab guide.

    // TODO: Save the received bytes in a buffer array and print it at the end of the program.
    volatile int STOP = FALSE;
    int nBytesBuf = 0;
    State estado = WAITING_FLAG1;
    unsigned char a, c;

    while (STOP == FALSE)
    {
        // Read one byte from serial port.
        // NOTE: You must check how many bytes were actually read by reading the return value.
        // In this example, we assume that the byte is always read, which may not be true.
        unsigned char byte;
        int bytes = readByteSerialPort(&byte);
        if (bytes <= 0) continue;
        nBytesBuf += bytes;

        printf("Byte received: 0x%02X\n", byte);

        if (estado == WAITING_FLAG1) {
            if (byte == FLAG) {
                estado = WAITING_A;
            }
        }
        else if (estado == WAITING_A) {
            if (byte == A_TX) {
                estado = WAITING_C;
                a = byte;
            }
            else if (byte == FLAG) {
            }
            else {
                estado = WAITING_FLAG1;
            }
        }
        else if (estado == WAITING_C) {
            if (byte == C_SET) {
                estado = WAITING_BCC;
                c = byte;
            }
            else if (byte == FLAG) {
                estado = WAITING_A;
            }
            else {
                estado = WAITING_FLAG1;
            }
        }
        else if (estado == WAITING_BCC) {
            if (byte == (a ^ c)) {
                estado = WAITING_FLAG2;
            }
            else if (byte == FLAG) {
                estado = WAITING_A;
            }
            else {
                estado = WAITING_FLAG1;
            }
        }
        else if (estado == WAITING_FLAG2) {
            if (byte == FLAG) {
                STOP = TRUE;
            }
            else {
                estado = WAITING_FLAG1;
            }
        }

    }

    unsigned char buf[5];

    buf[0] = FLAG;
    buf[1] = A_TX; 
    buf[2] = C_UA;
    buf[3] = (A_TX ^ C_UA);
    buf[4] = FLAG; 

    writeBytesSerialPort(buf, 5);

    sleep(1);

    printf("Total bytes received: %d\n", nBytesBuf);

    // Close serial port
    if (closeSerialPort() < 0)
    {
        perror("closeSerialPort");
        return -1;
    }

    printf("Serial port %s closed\n", llParameters.serialPort);

    return 0;
}

////////////////////////////////////////////////
// LLSEND
////////////////////////////////////////////////
int llSend(const unsigned char *buf, int bufSize)
{
    // TODO: Implement this function

    return 0;
}

////////////////////////////////////////////////
// LLRECEIVE
////////////////////////////////////////////////
int llReceive(unsigned char *packet)
{
    // TODO: Implement this function

    return 0;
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
