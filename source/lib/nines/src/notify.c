#include "../include/notify.h"

void notify_send(const char *fmt, ...)
{
    notify_request_t request;
    va_list args;

    memset(&request, 0, sizeof(request));
    va_start(args, fmt);
    vsnprintf(request.message, sizeof(request.message), fmt, args);
    va_end(args);

    (void)sceKernelSendNotificationRequest(0, &request, sizeof(request), 0);
}