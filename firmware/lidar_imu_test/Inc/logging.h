/* Sortie sur le port serie du ST-LINK */
#ifndef LOGGING_H
#define LOGGING_H
void Journal(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
#define LogInfo(...) Journal(__VA_ARGS__)
#endif
