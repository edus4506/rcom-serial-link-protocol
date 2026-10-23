// RCOM 2026/2027
//
// Application layer protocol implementation

#include "application_layer.h"
#include "link_layer.h"

#include <stdio.h>
#include <string.h>

#define MAX_FRAGMENT (MAX_PAYLOAD_SIZE - 3)

static int buildCPack(unsigned char c, long fileSize, const char *name, unsigned char *packet) {
    int nameLen = strlen(name);
    if (nameLen > 255) return -1;

    int i = 0;
    packet[i++] = c;

    packet[i++] = 0;
    packet[i++] = 4;
    packet[i++] = (fileSize >> 24) & 0xFF;
    packet[i++] = (fileSize >> 16) & 0xFF;
    packet[i++] = (fileSize >> 8) & 0xFF;
    packet[i++] = fileSize & 0xFF;

    packet[i++] = 1;
    packet[i++] = nameLen;
    memcpy(&packet[i], name, nameLen);
    i += nameLen;

    return i;
}

static int sendFile(LinkLayer llParameters, const char *filename){
    FILE *f = fopen(filename, "rb");
    if (f == NULL) {
        perror("fopen");
        return -1; 
    }

    fseek(f, 0, SEEK_END);
    long fileSize = ftell(f);
    fseek(f, 0, SEEK_SET);

    if(llOpenTx(llParameters) < 0) {
        printf("could not open the link\n");
        fclose(f);
        return -1;
    }

    unsigned char packet[MAX_PAYLOAD_SIZE];

    int len = buildCPack(1, fileSize, filename, packet);

    if(len < 0 || llSend(packet, len) < 0) {
        printf("Failed to send Start\n");
        fclose(f);
        return -1;
    }

    return 0;
}

void applicationLayer(const char *serialPort, const char *role, int baudRate,
                      int nTries, int timeout, const char *filename)
{
    // ----------------------------------------------------
    // TODO: Adapt and extend this code according to the specifications of the project.
    // ----------------------------------------------------

    LinkLayer llParameters = {
        .baudRate = baudRate,
        .nRetransmissions = nTries,
        .timeout = timeout,
    };
    strcpy(llParameters.serialPort, serialPort);

    if (strcmp(role, "tx") == 0)
    {
        llOpenTx(llParameters);
    }
    else if (strcmp(role, "rx") == 0)
    {
        llOpenRx(llParameters);
    }
    else
    {
        printf("Invalid role: %s. Must be 'tx' or 'rx'.\n", role);
        return;
    }
}
