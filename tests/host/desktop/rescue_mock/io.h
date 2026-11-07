#ifndef CIUKI_RESCUE_MOCK_IO_H
#define CIUKI_RESCUE_MOCK_IO_H
#ifndef O_BINARY
#define O_BINARY 0x8000
#endif
long long _lseeki64(int,long long,int);
int _commit(int);
#endif
