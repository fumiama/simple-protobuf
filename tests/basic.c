#include <stdio.h>
#include <string.h>
#include <inttypes.h>
#include <stdlib.h>
#include "simple_protobuf.h"

struct TEST {
    uint8_t a;
    uint16_t b;
    uint32_t c;
    uint64_t d;
    char e[256];
};

struct TEST t;

int main(void) {
    int i;
    t.a = 0xAB;
    t.b = 0xCDEF;
    t.c = 0xCCDDEE;
    t.d = 0xABCDEF12345678;
    strcpy(t.e, "Hello world! This is a message from simple protobuf.");
    uint32_t* items_len = align_struct(sizeof(struct TEST), 5, &t.a, &t.b, &t.c, &t.d, &t.e);
    if (!items_len) {
        perror("[SPB] align");
        return EXIT_FAILURE;
    }
    for(i = 0; i < 5; i++) {
        printf("Item %d has aligned size %u\n", i, items_len[i]);
    }
    FILE* fp = fopen("test.sp", "wb");
    if(fp) {
        long written = set_pb(fp, items_len, sizeof(struct TEST), &t);
        int closed = fclose(fp);
        if (written != 5 || closed) {
            perror("[SPB] write");
            remove("test.sp");
            free(items_len);
            return EXIT_FAILURE;
        }
        memset(&t, 0, sizeof(struct TEST));
        puts("Write file succeed.");
        fp = NULL;
        fp = fopen("test.sp", "rb");
        if(fp) {
            simple_pb_t* spb = get_pb(fp);
            if (!spb || spb->struct_len != sizeof(t)) {
                fprintf(stderr, "[SPB] invalid record\n");
                free(spb);
                fclose(fp);
                remove("test.sp");
                free(items_len);
                return EXIT_FAILURE;
            }
            memcpy(&t, spb->target, sizeof(struct TEST));
            printf("a:%u\nb:%u\nc:%u\nd:%" PRIu64 "\ne:%s\n", t.a, t.b, t.c, t.d, t.e);
            printf("Struct size: %u, read: %u\n", spb->struct_len, spb->real_len);
            free(spb);
            if (fclose(fp)) {
                perror("[SPB] close");
                remove("test.sp");
                free(items_len);
                return EXIT_FAILURE;
            }
        } else {
            perror("[SPB]");
            remove("test.sp");
            free(items_len);
            return EXIT_FAILURE;
        }
        remove("test.sp");
    } else {
        perror("[SPB]");
        free(items_len);
        return EXIT_FAILURE;
    }
    free(items_len);
    return EXIT_SUCCESS;
}
