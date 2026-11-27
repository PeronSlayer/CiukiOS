/* fx-ota ssh: Dropbear compile-time options for the CiukiOS SSH service
 * (/System/Services/sshd). Server only, LAN only, public-key authentication,
 * ed25519 host key generated on first use under the SYSTEM-only
 * /System/Security/SSH. Every value not set here is default_options.h.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_DROPBEAR_LOCALOPTIONS_H
#define CIUKI_DROPBEAR_LOCALOPTIONS_H

/* Server listener and the per-connection child (spawned with the accepted
 * socket as fd 0 and the pre-auth pipe as fd 3: `sshd -i -2 3`). */
#define NON_INETD_MODE 1
#define INETD_MODE 1
#define DROPBEAR_REEXEC 0

/* Host keys: ed25519 (OpenSSH default) under the SECRET system folder; the
 * service passes -R so a missing key is generated at the first connection. */
#define DSS_PRIV_FILENAME "/System/Security/SSH/dropbear_dss_host_key"
#define RSA_PRIV_FILENAME "/System/Security/SSH/dropbear_rsa_host_key"
#define ECDSA_PRIV_FILENAME "/System/Security/SSH/dropbear_ecdsa_host_key"
#define ED25519_PRIV_FILENAME "/System/Security/SSH/dropbear_ed25519_host_key"
#define DROPBEAR_DELAY_HOSTKEY 1

/* Algorithms: ed25519 only for host and user keys (one host key, generated
 * at service start: design D7). RSA is off entirely, so RSA user keys are
 * not accepted either (a 2048-bit host key generation would take minutes on
 * a Pentium III); DSS and ECDSA are off as well. */
#define DROPBEAR_RSA 0
#define DROPBEAR_DSS 0
#define DROPBEAR_ECDSA 0
#define DROPBEAR_ED25519 1
#define DROPBEAR_SK_KEYS 0
#define DROPBEAR_CURVE25519 1
#define DROPBEAR_ECDH 1
#define DROPBEAR_DH_GROUP14_SHA256 1
#define DROPBEAR_DH_GROUP16 0
/* Post-quantum hybrids need ~200 KiB of stack/heap per exchange; the
 * i686 trial machines manage, but they double the connection time on a
 * Pentium III. Off: ssh falls back to curve25519-sha256 (RFC 8731). */
#define DROPBEAR_SNTRUP761 0
#define DROPBEAR_MLKEM768 0
#define DROPBEAR_AES128 1
#define DROPBEAR_AES256 1
#define DROPBEAR_CHACHA20POLY1305 1
#define DROPBEAR_ENABLE_CTR_MODE 1
#define DROPBEAR_SHA2_256_HMAC 1

/* Authentication: public keys from the per-account authorized_keys file
 * (apps/sshd/port/ciuki_auth.c). Passwords stay compiled out until the
 * CiukiOS AUTH service offers a verification route to this role (design D4). */
#define DROPBEAR_SVR_PUBKEY_AUTH 1
#define DROPBEAR_SVR_PUBKEY_OPTIONS 1
#define DROPBEAR_SVR_PASSWORD_AUTH 0
#define DROPBEAR_SVR_PAM_AUTH 0
/* The service runs as SYSTEM and the account is checked by name: keep the
 * multi-user checks (uid 0 may log any account in) but never setuid(). */
#define DROPBEAR_SVR_MULTIUSER 1
#define DROPBEAR_SVR_DROP_PRIVS 0

/* No forwarding, agent, X11 or client features in the service image. */
#define DROPBEAR_SVR_LOCALTCPFWD 0
#define DROPBEAR_SVR_REMOTETCPFWD 0
#define DROPBEAR_SVR_LOCALSTREAMFWD 0
#define DROPBEAR_SVR_REMOTESTREAMFWD 0
#define DROPBEAR_SVR_AGENTFWD 0
#define DROPBEAR_CLI_AGENTFWD 0
#define DROPBEAR_X11FWD 0
#define DROPBEAR_CLI_LOCALTCPFWD 0
#define DROPBEAR_CLI_REMOTETCPFWD 0
#define DROPBEAR_CLI_PROXYCMD 0
#define DROPBEAR_CLI_NETCAT 0
#define DROPBEAR_USER_ALGO_LIST 0
#define DROPBEAR_CLI_PASSWORD_AUTH 0
#define DROPBEAR_CLI_PUBKEY_AUTH 0

/* scp is the file transfer (the session runs /WINDOWS/COMMAND/scp -t|-f through the shell); no
 * sftp-server in the first port. The message of the day is not used. */
#define DROPBEAR_SFTPSERVER 0
#define DO_MOTD 0
#define DO_HOST_LOOKUP 0
#define LOG_COMMANDS 1
#define DROPBEAR_SMALL_CODE 1

/* Shell and PATH of CiukiOS. */
#define DEFAULT_PATH "/Programs:/System"
#define DEFAULT_ROOT_PATH "/Programs:/System"
#define DROPBEAR_PIDFILE "/System/Logs/sshd.pid"

/* Bounds that fit the lwIP socket budget (48 sockets, listen backlog 4) and
 * the process table (CIUKI_PROCESS_MAX 64): two channels per connection (one
 * shell plus one exec/scp), two pre-authentication connections, and the
 * listener's own cap of CIUKI_SSH_SESSIONS_MAX authenticated sessions
 * (ciuki_guard.c). */
#define MAX_CHANNELS 2
#define MAX_UNAUTH_PER_IP 2
#define MAX_UNAUTH_CLIENTS 2
#define MAX_AUTH_TRIES 6
#define DEFAULT_IDLE_TIMEOUT 0
#define DEFAULT_KEEPALIVE 60

#endif
