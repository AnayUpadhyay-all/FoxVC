use std::io::{Read, Write};
use std::net::TcpListener;

fn main() {
    let args: Vec<String> = std::env::args().collect();
    let port = args.get(1).map(|s| s.as_str()).unwrap_or("18903");
    let max_reqs: usize = args.get(2).and_then(|s| s.parse().ok()).unwrap_or(2000);
    let listener = TcpListener::bind(format!("127.0.0.1:{}", port)).unwrap();
    let resp = b"HTTP/1.1 200 OK\r\nContent-Length: 4\r\nConnection: close\r\n\r\npong";
    let mut buf = [0u8; 1024];
    for _ in 0..max_reqs {
        if let Ok((mut stream, _)) = listener.accept() {
            let _ = stream.read(&mut buf);
            let _ = stream.write_all(resp);
        }
    }
}
