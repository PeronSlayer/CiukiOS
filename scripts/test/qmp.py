"""Small bounded synchronous QMP client; events are retained, never ignored."""
import json
import socket
import time
from resources import LOG_CAP


class ScreendumpWithheld(OSError):
    """fx-hlacc3: no screendump while private input may be on screen (an
    OSError, so pacing and failure captures treat it as an unreadable screen)."""


class QMP:
    def __init__(self,path,log,transport=None):
        self.socket=transport or socket.socket(socket.AF_UNIX,socket.SOCK_STREAM)
        if transport is None:
            self.socket.settimeout(.3);self.socket.connect(str(path))
        self.buffer=b'';self.log=log;self.events=[];self.counter=0
        # Repeated identical query-status exchanges are not logged: the run loop
        # polls every 25 ms and 40k polls filled the 4 MiB log in a 17-minute
        # DOOM case (lead, 2026-10-12). The first reply and every change stay.
        self.deferred=None;self.deferred_id=None;self.last_status=None
        # fx-hlacc3: while a private input (a CD key typed by the acceptance
        # runner) may be on screen, no screendump is taken: the reason is set
        # by the runner and cleared once the field is gone.
        self.withhold_screendump=None;self.private_id=None
        self.greeting=self.read()
        if 'QMP' not in self.greeting: raise RuntimeError('missing QMP greeting')
        self.command('qmp_capabilities')

    def read(self):
        while b'\n' not in self.buffer:
            chunk=self.socket.recv(4096)
            if not chunk: raise RuntimeError('QMP disconnected')
            self.buffer+=chunk
            if len(self.buffer)>LOG_CAP: raise RuntimeError('QMP frame exceeds cap')
        line,self.buffer=self.buffer.split(b'\n',1)
        result=json.loads(line)
        if self.deferred is not None and result.get('id')==self.deferred_id:
            same=result.get('return')==self.last_status and 'error' not in result
            self.last_status=result.get('return')
            payload=self.deferred;self.deferred=None;self.deferred_id=None
            if same: return result
            if self.log.tell()+len(payload)>LOG_CAP:raise RuntimeError('QMP log exceeds cap')
            self.log.write(payload)
        if self.private_id is not None and result.get('id')==self.private_id and 'error' in result:
            # QEMU's error text may quote the refused argument (a private key).
            line=json.dumps({'error':{'class':result['error'].get('class','GenericError'),'desc':'<private>'},'id':self.private_id}).encode()
        if self.log.tell()+len(line)+1>LOG_CAP: raise RuntimeError('QMP log exceeds cap')
        self.log.write(line+b'\n');self.log.flush()
        if 'event' in result: self.events.append(result)
        return result

    def send(self,payload):
        # A loaded host can report EAGAIN on the socket: three calibration runs
        # aborted within 12 s with "[Errno 11] Resource temporarily
        # unavailable" (2026-10-31 10:15). Send with explicit progress, so a
        # retry never duplicates bytes, within the reply deadline.
        if not hasattr(self.socket,'send'):self.socket.sendall(payload);return   # test transports
        view=memoryview(payload);deadline=time.monotonic()+10
        while view:
            try:sent=self.socket.send(view)
            except (socket.timeout,BlockingIOError,InterruptedError):
                if time.monotonic()>=deadline:raise TimeoutError('QMP send deadline')
                time.sleep(.01);continue
            view=view[sent:]

    def command(self,name,arguments=None,private=False):
        """private (fx-hlacc3): the arguments carry private input (keys of a
        secret); qmp.log records the command with its arguments replaced by
        "<private>" and an error is reported without QEMU's description."""
        if name=='screendump' and self.withhold_screendump:
            raise ScreendumpWithheld('screendump withheld: '+self.withhold_screendump)
        self.counter+=1;identifier=self.counter
        data={'execute':name,'id':identifier}
        if arguments is not None:data['arguments']=arguments
        payload=json.dumps(data).encode()+b'\n'
        logged=json.dumps({'execute':name,'id':identifier,'arguments':'<private>'}).encode()+b'\n' if private else payload
        self.private_id=identifier if private else None
        if name=='query-status' and arguments is None:
            self.deferred=payload;self.deferred_id=identifier
        else:
            if self.log.tell()+len(logged)>LOG_CAP:raise RuntimeError('QMP log exceeds cap')
            self.log.write(logged);self.log.flush()
        self.send(payload);del payload,data
        # A busy TCG guest (DOOM at full CPU under a loaded host) answers QMP
        # slower than the 0.3 s socket timeout: wait for the reply up to 10 s
        # (lead fix 2026-10-12: doom-qemu-t23 ended 'timed out' in loop 2).
        deadline=time.monotonic()+10
        while time.monotonic()<deadline:
            try:result=self.read()
            except (socket.timeout,BlockingIOError,InterruptedError):continue
            if result.get('id')==identifier:
                if 'error' in result:
                    raise RuntimeError('QMP command failed: '+('private input refused' if private else str(result['error'])))
                return result.get('return')
        # TimeoutError: run.py classifies it as a case timeout (timeout.occurred),
        # like a socket timeout; a RuntimeError here bypassed that classification
        # (runner test test_timeout_identifies_pending_cut_and_arm, qmp phase).
        raise TimeoutError('QMP response deadline')

    def input_events(self,events,private=False):
        """QAPI InputEvent: qcode keys, relative motion and buttons (PS/2 or USB).
        private (fx-hlacc3): keys of a secret, never written to qmp.log."""
        if not isinstance(events,list) or not 1<=len(events)<=64:
            raise ValueError('input batch must contain 1..64 events')
        for event in events:
            kind=event.get('type');data=event.get('data',{})
            if kind=='key':
                key=data.get('key',{})
                valid=(type(data.get('down')) is bool and key.get('type')=='qcode'
                       and isinstance(key.get('data'),str) and key['data'].isascii())
            elif kind=='rel':
                valid=data.get('axis') in ('x','y') and type(data.get('value')) is int and abs(data['value'])<=32767
            elif kind=='btn':
                valid=data.get('button') in ('left','middle','right','wheel-up','wheel-down') and type(data.get('down')) is bool
            else:valid=False
            if not valid:raise ValueError('invalid input-send-event batch')
        return self.command('input-send-event',{'events':events},private=private)

    def close(self): self.socket.close()


def writes(stats):
    return {s.get('device',str(i)):{k:s['stats'].get(k,0) for k in
            ('rd_bytes','rd_operations','wr_bytes','wr_operations','flush_operations')} for i,s in enumerate(stats)}
