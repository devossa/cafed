import socket
import time

s = socket.create_connection(("localhost", 6969))
s.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
# Worst case scenario which will pretty much never happen
for b in b"GET /index.html HTTP/1.1\r\nHost: localhost\r\n\r\n":
    s.send(bytes([b]))
    time.sleep(2)
print(s.recv(4096).decode(errors="replace"))
