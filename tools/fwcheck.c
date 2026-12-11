/* fwcheck <r3.upt> : sur le PC, le meme controle que fait hibyui avant de redemarrer en recovery (app/fwupd.c). */
#include <stdio.h>
#include "fwupd.h"

int main(int argc, char **argv)
{
    if (argc != 2) return 2;
    char ver[40];
    int r = fw_verify(argv[1], ver, sizeof ver);
    printf("fwcheck : %s (code %d, version %s)\n", r == FW_OK ? "OK" : "REFUSE", r, ver);
    return r != FW_OK;
}
