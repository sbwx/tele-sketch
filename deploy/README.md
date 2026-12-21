# Broker setup

Runs on the home server. The boards never accept an inbound connection, they both
dial out to this, which is what lets them sync across different networks.

```
board A ---wss:443---\
                      Cloudflare edge --- cloudflared --- mosquitto
board B ---wss:443---/                      outbound       loopback only
browser ---wss:443---/
```

## Mosquitto

Copy `mosquitto.conf` into place, then make an account per board and one for the
viewer:

```
mosquitto_passwd -c /etc/mosquitto/passwd board-a
mosquitto_passwd    /etc/mosquitto/passwd board-b
mosquitto_passwd    /etc/mosquitto/passwd viewer
```

## Cloudflared

```
cloudflared tunnel create tele-sketch
cloudflared tunnel route dns tele-sketch mqtt.<your domain>
```

Put the tunnel id into `cloudflared.yml` in both places, set the hostname, then run
it as a service. No port forwarding, no DNS record to maintain, no certificate to
renew, and the home IP is never exposed.

## Firmware side

`idf.py menuconfig`, under `tele-sketch`:

- Broker URI `wss://mqtt.<your domain>/mqtt`
- Broker username and password, one account per board
- Room, the same on both boards
- Device id, different on each board

These seed NVS on first boot. After that NVS wins, so changing broker or network
does not need a rebuild.

## Worth knowing

- Cloudflare drops idle websockets after about 100 seconds. The firmware keepalive is
  30 seconds, well under it.
- `persistence true` here and `clean_session false` on the board are a pair. If either
  is missing, offline queueing fails quietly and you only find out by losing strokes.

## The test that actually matters

Pull one board off the network, draw on the other, bring the first back, and check the
strokes it missed arrive. That is the one thing that silently does not work if the
persistence settings are wrong.

Test with two boards on genuinely different networks, not two on the same LAN. A LAN
test proves nothing about the NAT traversal that is the whole point.
