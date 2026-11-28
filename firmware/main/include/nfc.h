// nfc.h —— PN532 标签读写与限时只读 Type 4A 配网模拟
#pragma once

int nfc_init(void);
int nfc_read(void);
int nfc_write(const char *type, const char *value);
int nfc_provision(void);
void nfc_stop(void);
