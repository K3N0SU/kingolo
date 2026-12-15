#ifndef DRV_SENSORS_H
#define DRV_SENSORS_H
void sensors_init(void);
float sensors_cpu_temp(void);
const char *sensors_cpu_model(void);
int sensors_threads(void);
int sensors_virtual(void);
#endif
