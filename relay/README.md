# Run your own server

The relay server connects players over the internet. Players don't need to open anything on their own routers, only the server does. It passes the race traffic between them and stores nothing.

You don't need this to play. The game already uses a public server. Run your own for a club, an event, or a network without internet.

It is one small Python program. Choose one way:

| Way | Good for |
|---|---|
| [Windows](#windows) | A PC at home, with a double-click |
| [Docker on Linux](#docker-on-linux) | A rented server (VPS) or a NAS |
| [Linux without Docker](#linux-without-docker) | A rented server or a Raspberry Pi |

The server needs very little: about 10 MB of memory, and about 50 KB/s of traffic each way for every player after the first.

## Get the files

Download the [source code as a ZIP](https://github.com/iGThomas/NASCAR_GVR/archive/refs/heads/main.zip) and unzip it. The server is in the `relay` folder.

## Windows

1. Double-click `Start-Relay.bat` in the `relay` folder. Click **Run** if Windows warns about an unknown publisher.
2. Click **Yes** when Windows asks for permission. This opens UDP port 22600 in the Windows firewall.
3. The server is ready when the window says `NASCAR relay listening on UDP 22600`.

Keep the window open while people play. Close it to stop the server. The PC does not go to sleep while the server runs.

Python does not have to be installed. When it is missing, the first start downloads a private copy into the `relay` folder.

To remove everything, delete the folder. This command, in a Command Prompt opened as administrator, removes the firewall rule:

```
netsh advfirewall firewall delete rule name="NASCAR relay UDP 22600"
```

## Docker on Linux

These commands are for Ubuntu and Debian. Skip the first two when Docker is already installed.

```
sudo apt update
sudo apt install docker.io docker-compose-v2
mkdir nascar-relay
cd nascar-relay
curl -LO https://raw.githubusercontent.com/iGThomas/NASCAR_GVR/main/relay/nascar_relay.py
curl -LO https://raw.githubusercontent.com/iGThomas/NASCAR_GVR/main/relay/docker-compose.yml
sudo docker compose up -d
sudo ufw allow 22600/udp
```

The last command opens the port when the server uses the `ufw` firewall.

| To | Command |
|---|---|
| See who connects | `sudo docker logs -f nascar-relay` |
| Stop the server | `sudo docker compose down` |
| Update it | Run the first `curl` command again, then `sudo docker compose restart` |

The server starts again by itself after a reboot.

On Windows, use `Start-Relay.bat` instead of Docker. The Docker setup uses the Linux host network, so the server sees each player's own address.

## Linux without Docker

It needs Python 3.8 or newer, which most systems already have.

```
curl -LO https://raw.githubusercontent.com/iGThomas/NASCAR_GVR/main/relay/nascar_relay.py
curl -LO https://raw.githubusercontent.com/iGThomas/NASCAR_GVR/main/relay/nascar-relay.service
sudo mkdir -p /opt/nascar-relay
sudo cp nascar_relay.py /opt/nascar-relay/
sudo cp nascar-relay.service /etc/systemd/system/
sudo systemctl enable --now nascar-relay
sudo ufw allow 22600/udp
```

| To | Command |
|---|---|
| See who connects | `sudo journalctl -fu nascar-relay` |
| Stop the server | `sudo systemctl disable --now nascar-relay` |
| Update it | Repeat the first `curl` and `cp` commands, then `sudo systemctl restart nascar-relay` |

To try it once without installing anything, run `python3 nascar_relay.py`.

## Let people in from the internet

- **A rented server:** open UDP port 22600 in the provider's firewall too, if it has one.
- **A PC at home:** forward UDP port 22600 on your router to that PC. Your router's manual calls this port forwarding. Players then use your public IP address, which a site such as https://ifconfig.me shows.
- **Only your own network:** nothing to do on the router. Players use the server's local address, such as `192.168.1.20`. The command `ipconfig` shows it on Windows, `hostname -I` on Linux.

Players in the same house as the server should use its local address.

## Check that it answers

Run this on another PC, with your server's name or address:

```
Start-Relay.bat --check play.example.com:22600
```

On Linux: `python3 nascar_relay.py --check play.example.com:22600`

`OK: the relay at ... answers` means players can connect. `No answer` means the server is not running, or the port is still closed somewhere.

On Windows, a firewall question about Python that was answered with **Cancel** keeps blocking the server. Open **Allow an app through Windows Firewall** and tick Python there.

## What players set

Every player changes this in `nascar_settings.ini`, under `[Multiplayer]`:

```
Relay = play.example.com:22600
```

Everything else stays as it is. Everyone on the server then meets in its public lobby. See [Multiplayer](../docs/MULTIPLAYER.md) for private rooms and the other ways to play.

## Settings

Change these in `docker-compose.yml` or in `nascar-relay.service`. On Windows, set them with `setx`, for example `setx RELAY_PORT 22700`, and start the server again.

| Setting | Default | What it does |
|---|---|---|
| `RELAY_PORT` | 22600 | The UDP port. Open the same port in the firewall. |
| `RELAY_MAX_ROOMS` | 100 | How many rooms can be open at once |
| `RELAY_RATE_KBPS` | 2048 | The most traffic one player may send, in KB/s |

The log shows room names and player numbers. It never shows IP addresses or player names.
