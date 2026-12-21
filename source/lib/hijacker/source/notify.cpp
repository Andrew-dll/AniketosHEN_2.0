#include "notify.hpp"

void printf_notification(const char *fmt, ...) {
	OrbisNotificationRequest notification{};

	va_list args{};
	va_start(args, fmt);
	const int length = vsnprintf(notification.message, sizeof(notification.message), fmt, args);
	va_end(args);

	if (length > 0) {
		const size_t written = static_cast<size_t>(length);
		const size_t last = written < sizeof(notification.message)
			? written - 1
			: sizeof(notification.message) - 2;
		if (notification.message[last] == '\n') {
			notification.message[last] = '\0';
		}
	}
	sceKernelSendNotificationRequest(0, &notification, sizeof(notification), 0);
}
