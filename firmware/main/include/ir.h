// ir.h —— 38kHz 红外收发、学习与命名记录
#pragma once

#include <stdint.h>

int ir_init(void);
int ir_learn(const char *name);
int ir_send(const char *name);
int ir_list(void);
int ir_delete(const char *name);
void ir_stop(void);
