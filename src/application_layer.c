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

    int read; 

    while((read = fread(&packet[3], 1, MAX_FRAGMENT, f)) > 0) {
        packet[0] = 2;
        packet[1] = (read >> 8) & 0xFF;
        packet[2] = read & 0xFF;

        if(llSend(packet, read + 3) < 0) {
            printf("Failed to send Data\n");
            fclose(f);
            return -1;
        }
    }

    len = buildCPack(3, fileSize, filename, packet);

    if(len < 0 || llSend(packet, len) < 0) {
        printf("Failed to send End\n");
        fclose(f);
        return -1;
    }

    fclose(f);

    if(llCloseTx() < 0) {
        printf("Failed to close the link\n");
        return -1;
    }

    return 0;
}

static long readCPack(const unsigned char *packet, int n, char *name) {
    long fileSize = -1;
    name[0] = '\0';

    int i = 1;
    while(i + 2 <= n) {
        unsigned char t = packet[i];
        unsigned char l = packet[i + 1];
        if(i + 2 + l > n) break;

        if(t == 0) {
            fileSize = 0;
            for(int j = 0; j < l; j++)
                fileSize = (fileSize << 8) | packet[i + 2 + j];
        }
        else if(t == 1) {
            memcpy(name, &packet[i + 2], l);
            name[l] = '\0';
        }

        i += 2 + l;
    }

    return fileSize;
}

static int receiveFile(LinkLayer llParameters, const char *filename) {
    if(llOpenRx(llParameters) < 0) {
        printf("Could not open the link\n");
        return -1;
    }

    unsigned char packet[MAX_PAYLOAD_SIZE + 1];
    FILE *f = NULL;
    char name[256] = "";
    long fileSize = -1;
    long total = 0;

    while(1) {
        int n = llReceive(packet);
        if(n < 0) {
            printf("Failed to receive packet\n");
            if(f) fclose(f);
            return -1;
        }

        if(packet[0] == 1) {
            fileSize = readCPack(packet, n, name);
            printf("Receiving %s (%ld bytes)\n", name, fileSize);

            f = fopen(filename, "wb");
            if(f == NULL) {
                perror("fopen");
                return -1;
            }
        }
        else if(packet[0] == 2) {
            if(f == NULL) continue;

            int k = 256 * packet[1] + packet[2];
            if(k != n - 3) {
                printf("Warning: DATA packet says %d bytes but carries %d\n", k, n - 3);
                continue;
            }

            fwrite(&packet[3], 1, k, f);
            total += k;
        }
        else if(packet[0] == 3) {
            char endName[256];
            long endSize = readCPack(packet, n, endName);
            if(endSize != fileSize || strcmp(endName, name) != 0)
                printf("Warning: END packet does not match START\n");
            break;
        }
    }

    if(f) fclose(f);

    if(total != fileSize)
        printf("Warning: expected %ld bytes, received %ld\n", fileSize, total);

    if(llCloseRx() < 0) {
        printf("Failed to close the link\n");
        return -1;
    }

    return 0;
}

void applicationLayer(const char *serialPort, const char *role, int baudRate,
                      int nTries, int timeout, const char *filename)
{
    LinkLayer llParameters = {
        .baudRate = baudRate,
        .nRetransmissions = nTries,
        .timeout = timeout,
    };
    strcpy(llParameters.serialPort, serialPort);

    if (strcmp(role, "tx") == 0)
    {
        if (sendFile(llParameters, filename) < 0)
            printf("Transmission failed\n");
    }
    else if (strcmp(role, "rx") == 0)
    {
        if (receiveFile(llParameters, filename) < 0)
            printf("Reception failed\n");
    }
    else
    {
        printf("Invalid role: %s. Must be 'tx' or 'rx'.\n", role);
        return;
    }
}
