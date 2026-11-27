/* fx-ota ssh: priorities only; DISABLE_SYSLOG routes dropbear_log() to the
 * CiukiOS kernel log and C:\SYSTEM\LOGS\SSH.LOG (ciuki_log.c).
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_PORT_SYSLOG_H
#define CIUKI_PORT_SYSLOG_H
#define LOG_EMERG 0
#define LOG_ALERT 1
#define LOG_CRIT 2
#define LOG_ERR 3
#define LOG_WARNING 4
#define LOG_NOTICE 5
#define LOG_INFO 6
#define LOG_DEBUG 7
#define LOG_PID 1
#define LOG_AUTHPRIV (10 << 3)
void openlog(const char *, int, int);
void syslog(int, const char *, ...);
void closelog(void);
#endif
