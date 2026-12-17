use std::env;
use std::fs::{self, File};
use std::io::{self, BufRead, BufReader, Read, Write};
use std::net::{TcpStream, ToSocketAddrs};
use std::process;
use std::time::{Duration, Instant};

const NET_CHUNK: usize = 4096;

fn read_line<R: Read>(r: &mut R) -> io::Result<String> {
    let mut buf = Vec::with_capacity(128);
    let mut byte = [0u8; 1];
    loop {
        if r.read(&mut byte)? == 0 {
            return Err(io::Error::new(io::ErrorKind::UnexpectedEof, "connection closed"));
        }
        if byte[0] == b'\n' {
            break;
        }
        if byte[0] != b'\r' {
            buf.push(byte[0]);
        }
    }
    Ok(String::from_utf8_lossy(&buf).into_owned())
}

fn read_exact_to_vec<R: Read>(r: &mut R, len: usize) -> io::Result<Vec<u8>> {
    let mut data = vec![0u8; len];
    r.read_exact(&mut data)?;
    Ok(data)
}

fn parse_size_header(hdr: &str) -> Result<usize, String> {
    hdr.strip_prefix("OK ")
        .and_then(|s| s.trim().parse::<usize>().ok())
        .ok_or_else(|| hdr.to_string())
}

fn parse_hex_bytes(hex: &str) -> Result<Vec<u8>, String> {
    let clean: String = hex.chars().filter(|c| !c.is_whitespace()).collect();
    if clean.len() % 2 != 0 || clean.is_empty() {
        return Err("La cadena hex debe tener longitud par y no estar vacía".into());
    }
    (0..clean.len())
        .step_by(2)
        .map(|i| u8::from_str_radix(&clean[i..i + 2], 16).map_err(|e| e.to_string()))
        .collect()
}

fn usage() -> ! {
    eprintln!(
        "Uso: wii-cli <host[:puerto]> <comando> [args...]\n\
         Comandos:\n  \
           ping\n  \
           info\n  \
           shell                         (sesión interactiva persistente)\n  \
           ls [ruta]                     (por defecto sd:/)\n  \
           get <remoto> <local>\n  \
           put <local> <remoto>\n  \
           rm <remoto>\n  \
           mkdir <ruta>\n  \
           rmdir <ruta>\n  \
           nand-ls [ruta]                (solo lectura)\n  \
           nand-get <remoto> <local>     (solo lectura)\n  \
           mem <hex_addr> <len>          (MEM1/MEM2/0xcd MMIO)\n  \
           mem-write <hex_addr> <hex>    (escribe bytes hex)\n  \
           poke32 <hex_addr> <hex_val>   (escribe u32)\n  \
           titles                        (lista Title IDs)\n  \
           usb-scan                      (escanea puertos USB/HID/VEN)\n  \
           tmd <title_id_hex>            (inspecciona contenidos TMD)\n  \
           launch <title_id_hex>\n  \
           ios-reload <num>\n  \
           reboot | poweroff | menu | stop (salir al HBC)"
    );
    process::exit(2);
}

fn connect(target: &str) -> io::Result<TcpStream> {
    let addr_str = if target.contains(':') {
        target.to_string()
    } else {
        format!("{target}:7331")
    };
    let addr = addr_str
        .to_socket_addrs()?
        .next()
        .ok_or_else(|| io::Error::new(io::ErrorKind::InvalidInput, "invalid host"))?;
    let stream = TcpStream::connect_timeout(&addr, Duration::from_secs(8))?;
    let _ = stream.set_nodelay(true);
    stream.set_read_timeout(Some(Duration::from_secs(25)))?;
    stream.set_write_timeout(Some(Duration::from_secs(25)))?;
    Ok(stream)
}

fn run_cmd(
    stream: &mut TcpStream,
    reader: &mut BufReader<TcpStream>,
    parts: &[&str],
) -> Result<bool, String> {
    if parts.is_empty() {
        return Ok(true);
    }
    let cmd = parts[0];
    match cmd {
        "quit" | "exit" => return Ok(false),
        "ping" => {
            stream.write_all(b"PING\n").map_err(|e| e.to_string())?;
            println!("{}", read_line(reader).map_err(|e| e.to_string())?);
        }
        "info" => {
            stream.write_all(b"INFO\n").map_err(|e| e.to_string())?;
            println!("{}", read_line(reader).map_err(|e| e.to_string())?);
        }
        "ls" | "nand-ls" | "titles" | "usb-scan" | "tmd" => {
            let wire = match cmd {
                "ls" => format!("LS {}\n", parts.get(1).copied().unwrap_or("sd:/")),
                "nand-ls" => format!("NAND_LS {}\n", parts.get(1).copied().unwrap_or("/")),
                "usb-scan" => "USB_SCAN\n".to_string(),
                "tmd" => {
                    if parts.len() < 2 {
                        return Err("Uso: tmd <title_id_hex>".into());
                    }
                    format!("TMD {}\n", parts[1])
                }
                _ => "TITLES\n".to_string(),
            };
            stream.write_all(wire.as_bytes()).map_err(|e| e.to_string())?;
            let hdr = read_line(reader).map_err(|e| e.to_string())?;
            if !hdr.starts_with("OK") {
                return Err(hdr);
            }
            if cmd == "tmd" {
                println!("{hdr}");
            }
            loop {
                let row = read_line(reader).map_err(|e| e.to_string())?;
                if row == "END" {
                    break;
                }
                println!("{row}");
            }
        }
        "get" | "nand-get" => {
            if parts.len() < 3 {
                return Err(format!("Uso: {cmd} <remoto> <local>"));
            }
            let wire = if cmd == "get" {
                format!("GET {}\n", parts[1])
            } else {
                format!("NAND_GET {}\n", parts[1])
            };
            let t0 = Instant::now();
            stream.write_all(wire.as_bytes()).map_err(|e| e.to_string())?;
            let hdr = read_line(reader).map_err(|e| e.to_string())?;
            let size = parse_size_header(&hdr)?;
            let data = read_exact_to_vec(reader, size).map_err(|e| e.to_string())?;
            fs::write(parts[2], &data).map_err(|e| e.to_string())?;
            let secs = t0.elapsed().as_secs_f64().max(0.001);
            println!(
                "Descargados {size} bytes -> {} ({:.1} KB/s)",
                parts[2],
                (size as f64 / 1024.0) / secs
            );
        }
        "put" => {
            if parts.len() < 3 {
                return Err("Uso: put <local> <remoto>".into());
            }
            let meta = fs::metadata(parts[1]).map_err(|e| e.to_string())?;
            let total = meta.len();
            let t0 = Instant::now();
            let wire = format!("PUT {total} {}\n", parts[2]);
            stream.write_all(wire.as_bytes()).map_err(|e| e.to_string())?;
            let resp = read_line(reader).map_err(|e| e.to_string())?;
            if resp != "READY" {
                return Err(resp);
            }
            let mut f = File::open(parts[1]).map_err(|e| e.to_string())?;
            let mut buf = [0u8; NET_CHUNK];
            loop {
                let n = f.read(&mut buf).map_err(|e| e.to_string())?;
                if n == 0 {
                    break;
                }
                stream.write_all(&buf[..n]).map_err(|e| e.to_string())?;
            }
            stream.flush().map_err(|e| e.to_string())?;
            let final_resp = read_line(reader).map_err(|e| e.to_string())?;
            let secs = t0.elapsed().as_secs_f64().max(0.001);
            println!(
                "{final_resp} ({total} bytes en {:.2}s, {:.1} KB/s)",
                secs,
                (total as f64 / 1024.0) / secs
            );
        }
        "rm" | "mkdir" | "rmdir" | "launch" | "ios-reload" => {
            if parts.len() < 2 {
                return Err(format!("Uso: {cmd} <arg>"));
            }
            let op = match cmd {
                "rm" => "RM",
                "mkdir" => "MKDIR",
                "rmdir" => "RMDIR",
                "launch" => "LAUNCH",
                _ => "IOS_RELOAD",
            };
            let wire = format!("{op} {}\n", parts[1]);
            stream.write_all(wire.as_bytes()).map_err(|e| e.to_string())?;
            println!("{}", read_line(reader).map_err(|e| e.to_string())?);
            if cmd == "launch" {
                return Ok(false);
            }
        }
        "mem" => {
            if parts.len() < 3 {
                return Err("Uso: mem <hex_addr> <len>".into());
            }
            let wire = format!("MEM {} {}\n", parts[1], parts[2]);
            stream.write_all(wire.as_bytes()).map_err(|e| e.to_string())?;
            let hdr = read_line(reader).map_err(|e| e.to_string())?;
            let size = parse_size_header(&hdr)?;
            let data = read_exact_to_vec(reader, size).map_err(|e| e.to_string())?;
            for (i, chunk) in data.chunks(16).enumerate() {
                print!("{:08x}: ", i * 16);
                for b in chunk {
                    print!("{b:02x} ");
                }
                println!();
            }
        }
        "mem-write" => {
            if parts.len() < 3 {
                return Err("Uso: mem-write <hex_addr> <hex>".into());
            }
            let bytes = parse_hex_bytes(parts[2])?;
            let wire = format!("MEM_WRITE {} {}\n", parts[1], bytes.len());
            stream.write_all(wire.as_bytes()).map_err(|e| e.to_string())?;
            let resp = read_line(reader).map_err(|e| e.to_string())?;
            if resp != "READY" {
                return Err(resp);
            }
            stream.write_all(&bytes).map_err(|e| e.to_string())?;
            println!("{}", read_line(reader).map_err(|e| e.to_string())?);
        }
        "poke32" => {
            if parts.len() < 3 {
                return Err("Uso: poke32 <hex_addr> <hex_val>".into());
            }
            let wire = format!("POKE32 {} {}\n", parts[1], parts[2]);
            stream.write_all(wire.as_bytes()).map_err(|e| e.to_string())?;
            println!("{}", read_line(reader).map_err(|e| e.to_string())?);
        }
        "reboot" | "poweroff" | "menu" | "stop" | "exit-app" => {
            let wire = if cmd == "stop" || cmd == "exit-app" {
                "EXIT\n".to_string()
            } else {
                format!("{}\n", cmd.to_uppercase())
            };
            stream.write_all(wire.as_bytes()).map_err(|e| e.to_string())?;
            println!("{}", read_line(reader).map_err(|e| e.to_string())?);
            return Ok(false);
        }
        _ => return Err(format!("Comando desconocido: {cmd}")),
    }
    Ok(true)
}

fn main() {
    let args: Vec<String> = env::args().collect();
    if args.len() < 3 {
        usage();
    }

    let host = &args[1];
    let mut stream = match connect(host) {
        Ok(s) => s,
        Err(e) => {
            eprintln!("Error conectando a {host}: {e}");
            process::exit(1);
        }
    };
    let mut reader = match stream.try_clone() {
        Ok(s) => BufReader::with_capacity(NET_CHUNK, s),
        Err(e) => {
            eprintln!("Error clonando socket: {e}");
            process::exit(1);
        }
    };

    if args[2] == "shell" {
        let stdin = io::stdin();
        for line in stdin.lock().lines() {
            let line = match line {
                Ok(l) => l,
                Err(_) => break,
            };
            let parts: Vec<&str> = line.split_whitespace().collect();
            match run_cmd(&mut stream, &mut reader, &parts) {
                Ok(true) => {}
                Ok(false) => break,
                Err(e) => eprintln!("Error: {e}"),
            }
        }
        let _ = stream.write_all(b"QUIT\n");
        let _ = read_line(&mut reader);
        return;
    }

    let parts: Vec<&str> = args[2..].iter().map(String::as_str).collect();
    match run_cmd(&mut stream, &mut reader, &parts) {
        Ok(true) => {
            let _ = stream.write_all(b"QUIT\n");
            let _ = read_line(&mut reader);
        }
        Ok(false) => {}
        Err(e) => {
            eprintln!("Error: {e}");
            process::exit(1);
        }
    }
}
