#ifndef DRAWERLOG_SD_STREAM_H
#define DRAWERLOG_SD_STREAM_H
#include "archive.h"
typedef enum { SD_INIT, SD_READ, SD_WRITE } sd_operation_t;
typedef enum { SD_MORE, SD_DONE, SD_FAILED } sd_result_t;
typedef struct {
    void (*select)(bool active);
    bool (*byte)(uint8_t tx, uint8_t *rx);
    void (*fast)(void);
    bool (*sector)(bool write, archive_entry_t *entry);
    unsigned phase, command, index, slot;
    uint32_t argument, started;
    sd_operation_t operation;
    bool high_capacity;
    archive_entry_t entry;
} sd_stream_t;
void sd_begin(sd_stream_t *sd, sd_operation_t op, unsigned slot, uint32_t now);
sd_result_t sd_pump(sd_stream_t *sd, uint32_t now);
void sd_board_init(sd_stream_t *sd);
#endif
