//! `#![no_std]` Rust MCP Streamable HTTP (`2025-03-26`) bridge for `ps5launcher`,
//! powered by `renan-marcel/ps5-mcp-core`.
//!
//! Linked directly into both `ps5launcher.elf` (PS5) and `build/host` (tests),
//! giving `ps5launcher` native `POST /mcp` on port 8744 with zero PC install and
//! memory-safe JSON-RPC parsing.
#![cfg_attr(not(test), no_std)]

use core::ffi::{c_char, c_int, c_void};
use core::fmt::Write;
use core::slice;

use ps5_mcp_core::auth::{is_valid_pin_bytes, AuthGuard, AuthOutcome};
use ps5_mcp_core::buf::StackBuf;
use ps5_mcp_core::http::{
    send_auth_failure, send_cors_preflight, send_http_response, send_pin_required, HttpMethod,
    HttpWriter,
};
use ps5_mcp_core::json::{json_get_bool, json_get_i64, json_get_str, unescape_json_str};
use ps5_mcp_core::mcp::{handle_mcp_http, send_tool_text, McpServerInfo, McpToolHandler};
use ps5_mcp_core::PIN_LEN;

const VERSION: &str = env!("CARGO_PKG_VERSION");

const INSTRUCTIONS: &str = "Controla payloads (.elf) e titulos instalados diretamente no PS5 pelo ps5launcher (MCP Streamable HTTP nativo em Rust/ps5-mcp-core). Consulte ps5_status antes de agir. Encerrar um titulo perde o progresso nao salvo: so use ps5_stop_title ou ps5_start_title com close_running=true quando solicitado. Cinco PINs errados seguidos bloqueiam o endpoint /mcp por 30 segundos.";

const TOOLS_JSON: &str = r#"[
{"name":"ps5_status","description":"Mostra o firmware, os payloads e os titulos do PS5, com estado e PID.","annotations":{"readOnlyHint":true,"destructiveHint":false,"idempotentHint":true,"openWorldHint":false},"inputSchema":{"type":"object","properties":{}}},
{"name":"ps5_list_processes","description":"Lista todos os processos do PS5 (PID, PPID, nome, tipo, titleId e inicio). Aceita filtros search e kind.","annotations":{"readOnlyHint":true,"destructiveHint":false,"idempotentHint":true,"openWorldHint":false},"inputSchema":{"type":"object","properties":{"search":{"type":"string","default":"","description":"Filtra por nome, PID ou ID do titulo."},"kind":{"type":"string","enum":["","system","payload","title"],"default":"","description":"Filtra por tipo de processo."}}}},
{"name":"ps5_recent_events","description":"Mostra a atividade recente do ps5launcher (acoes, avisos, erros e processos encerrados).","annotations":{"readOnlyHint":true,"destructiveHint":false,"idempotentHint":true,"openWorldHint":false},"inputSchema":{"type":"object","properties":{"limit":{"type":"integer","default":30,"minimum":1,"maximum":200}}}},
{"name":"ps5_start_payload","description":"Inicia um payload (.elf) ja presente no PS5.","annotations":{"readOnlyHint":false,"destructiveHint":false,"idempotentHint":false,"openWorldHint":false},"inputSchema":{"type":"object","required":["name"],"properties":{"name":{"type":"string","description":"Nome do arquivo .elf (ex.: ps5-inputd.elf)."}}}},
{"name":"ps5_stop_payload","description":"Encerra um payload iniciado pelo ps5launcher.","annotations":{"readOnlyHint":false,"destructiveHint":true,"idempotentHint":false,"openWorldHint":false},"inputSchema":{"type":"object","required":["name"],"properties":{"name":{"type":"string","description":"Nome do arquivo .elf."}}}},
{"name":"ps5_start_title","description":"Abre um jogo ou homebrew instalado pelo Title ID (ex.: PPSA99028).","annotations":{"readOnlyHint":false,"destructiveHint":true,"idempotentHint":false,"openWorldHint":false},"inputSchema":{"type":"object","required":["title_id"],"properties":{"title_id":{"type":"string","description":"Title ID (ex.: PPSA99028)."},"close_running":{"type":"boolean","default":false,"description":"Se true, encerra outro titulo aberto antes de iniciar."}}}},
{"name":"ps5_stop_title","description":"Encerra um jogo ou homebrew aberto pelo Title ID.","annotations":{"readOnlyHint":false,"destructiveHint":true,"idempotentHint":false,"openWorldHint":false},"inputSchema":{"type":"object","required":["title_id"],"properties":{"title_id":{"type":"string","description":"Title ID (ex.: PPSA99028)."}}}}
]"#;

type WriteFn = extern "C" fn(ctx: *mut c_void, data: *const u8, len: usize) -> bool;

extern "C" {
    fn ps5l_cb_status(out_json: *mut *mut c_char, out_len: *mut usize) -> c_int;
    fn ps5l_cb_processes(
        search: *const c_char,
        kind: *const c_char,
        out_json: *mut *mut c_char,
        out_len: *mut usize,
    ) -> c_int;
    fn ps5l_cb_events(limit: c_int, out_json: *mut *mut c_char, out_len: *mut usize) -> c_int;
    fn ps5l_cb_payload_action(
        name: *const c_char,
        start: bool,
        msg_out: *mut c_char,
        msg_cap: usize,
    ) -> c_int;
    fn ps5l_cb_title_action(
        title_id: *const c_char,
        start: bool,
        close_running: bool,
        msg_out: *mut c_char,
        msg_cap: usize,
    ) -> c_int;
    fn ps5l_cb_free(ptr: *mut c_char);
}

/// Separate PIN AuthGuard exclusively for `/mcp` (per design study: prevents
/// MCP client retries from locking out the web UI).
static mut MCP_AUTH: AuthGuard = AuthGuard::new(*b"000000");

struct CallbackWriter {
    ctx: *mut c_void,
    write_fn: WriteFn,
}

impl HttpWriter for CallbackWriter {
    fn write_all(&mut self, data: &[u8]) -> bool {
        (self.write_fn)(self.ctx, data.as_ptr(), data.len())
    }
}

/// Two-pass streaming JSON-escaped `TextContent` response supporting arbitrary
/// payload sizes (e.g. 90+ processes in `ps5_list_processes`) with zero heap!
fn send_streaming_tool_text<W: HttpWriter>(
    writer: &mut W,
    id_raw: &str,
    raw_text: &str,
    is_error: bool,
) {
    let mut prefix = StackBuf::<160>::new();
    let _ = write!(
        prefix,
        "{{\"jsonrpc\":\"2.0\",\"id\":{},\"result\":{{\"content\":[{{\"type\":\"text\",\"text\":\"",
        id_raw
    );
    let suffix: &[u8] = if is_error {
        b"\"}],\"isError\":true}}"
    } else {
        b"\"}],\"isError\":false}}"
    };

    // Pass 1: exact escaped length
    let mut escaped_len = 0usize;
    for b in raw_text.bytes() {
        escaped_len += match b {
            b'"' | b'\\' | b'\n' | b'\r' | b'\t' => 2,
            0x00..=0x1F => 6,
            _ => 1,
        };
    }

    let total_len = prefix.len() + escaped_len + suffix.len();
    let mut hdr = StackBuf::<512>::new();
    let _ = write!(
        hdr,
        "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: {}\r\nAccess-Control-Allow-Origin: *\r\nAccess-Control-Allow-Headers: X-PIN, Authorization, Content-Type, Accept, Mcp-Session-Id, MCP-Protocol-Version\r\nAccess-Control-Expose-Headers: Mcp-Session-Id\r\nAccess-Control-Allow-Methods: GET, POST, DELETE, OPTIONS\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n",
        total_len
    );
    if !writer.write_all(hdr.as_bytes()) || !writer.write_all(prefix.as_bytes()) {
        return;
    }

    // Pass 2: stream escaped text in 512-byte stack chunks
    let mut chunk = [0u8; 512];
    let mut pos = 0usize;
    for b in raw_text.bytes() {
        if pos + 8 > chunk.len() {
            if !writer.write_all(&chunk[..pos]) {
                return;
            }
            pos = 0;
        }
        match b {
            b'"' => {
                chunk[pos] = b'\\';
                chunk[pos + 1] = b'"';
                pos += 2;
            }
            b'\\' => {
                chunk[pos] = b'\\';
                chunk[pos + 1] = b'\\';
                pos += 2;
            }
            b'\n' => {
                chunk[pos] = b'\\';
                chunk[pos + 1] = b'n';
                pos += 2;
            }
            b'\r' => {
                chunk[pos] = b'\\';
                chunk[pos + 1] = b'r';
                pos += 2;
            }
            b'\t' => {
                chunk[pos] = b'\\';
                chunk[pos + 1] = b't';
                pos += 2;
            }
            0x00..=0x1F => {
                let mut tmp = StackBuf::<8>::new();
                let _ = write!(tmp, "\\u{:04x}", b);
                let tb = tmp.as_bytes();
                chunk[pos..pos + tb.len()].copy_from_slice(tb);
                pos += tb.len();
            }
            _ => {
                chunk[pos] = b;
                pos += 1;
            }
        }
    }
    if pos > 0 && !writer.write_all(&chunk[..pos]) {
        return;
    }
    let _ = writer.write_all(suffix);
}

fn to_c_buf<const N: usize>(s: &str, out: &mut [u8; N]) -> *const c_char {
    let mut dec = [0u8; N];
    let unesc = unescape_json_str(s, &mut dec);
    let bytes = unesc.as_bytes();
    let n = bytes.len().min(N - 1);
    out[..n].copy_from_slice(&bytes[..n]);
    out[n] = 0;
    out.as_ptr().cast()
}

fn cstr_to_str<'a>(buf: &'a [u8]) -> &'a str {
    let len = buf.iter().position(|&b| b == 0).unwrap_or(buf.len());
    core::str::from_utf8(&buf[..len]).unwrap_or("")
}

struct LauncherHandler;

impl McpToolHandler for LauncherHandler {
    fn server_info(&self) -> McpServerInfo {
        McpServerInfo {
            name: "ps5launcher",
            version: VERSION,
            instructions: INSTRUCTIONS,
            tools_json: TOOLS_JSON,
        }
    }

    fn call_tool<W: HttpWriter>(
        &mut self,
        name: &str,
        arguments_json: &str,
        id_raw: &str,
        writer: &mut W,
    ) {
        match name {
            "ps5_status" => {
                let mut ptr: *mut c_char = core::ptr::null_mut();
                let mut len: usize = 0;
                let rc = unsafe { ps5l_cb_status(&mut ptr, &mut len) };
                if rc == 0 && !ptr.is_null() {
                    let bytes = unsafe { slice::from_raw_parts(ptr.cast::<u8>(), len) };
                    let text = core::str::from_utf8(bytes).unwrap_or("{}");
                    send_streaming_tool_text(writer, id_raw, text, false);
                    unsafe { ps5l_cb_free(ptr) };
                } else {
                    send_tool_text(writer, id_raw, "Falha ao consultar status do PS5.", true);
                }
            }
            "ps5_list_processes" => {
                let search = json_get_str(arguments_json, "search").unwrap_or("");
                let kind = json_get_str(arguments_json, "kind").unwrap_or("");
                let mut sbuf = [0u8; 128];
                let mut kbuf = [0u8; 32];
                let sptr = to_c_buf(search, &mut sbuf);
                let kptr = to_c_buf(kind, &mut kbuf);
                let mut ptr: *mut c_char = core::ptr::null_mut();
                let mut len: usize = 0;
                let rc = unsafe { ps5l_cb_processes(sptr, kptr, &mut ptr, &mut len) };
                if rc == 0 && !ptr.is_null() {
                    let bytes = unsafe { slice::from_raw_parts(ptr.cast::<u8>(), len) };
                    let text = core::str::from_utf8(bytes).unwrap_or("[]");
                    send_streaming_tool_text(writer, id_raw, text, false);
                    unsafe { ps5l_cb_free(ptr) };
                } else {
                    send_tool_text(writer, id_raw, "Falha ao listar processos do PS5.", true);
                }
            }
            "ps5_recent_events" => {
                let limit = json_get_i64(arguments_json, "limit").unwrap_or(30).clamp(1, 200) as c_int;
                let mut ptr: *mut c_char = core::ptr::null_mut();
                let mut len: usize = 0;
                let rc = unsafe { ps5l_cb_events(limit, &mut ptr, &mut len) };
                if rc == 0 && !ptr.is_null() {
                    let bytes = unsafe { slice::from_raw_parts(ptr.cast::<u8>(), len) };
                    let text = core::str::from_utf8(bytes).unwrap_or("[]");
                    send_streaming_tool_text(writer, id_raw, text, false);
                    unsafe { ps5l_cb_free(ptr) };
                } else {
                    send_tool_text(writer, id_raw, "Falha ao consultar eventos recentes.", true);
                }
            }
            "ps5_start_payload" | "ps5_stop_payload" => {
                let Some(pname) = json_get_str(arguments_json, "name") else {
                    send_tool_text(writer, id_raw, "Parametro obrigatorio 'name' ausente.", true);
                    return;
                };
                let mut nbuf = [0u8; 128];
                let nptr = to_c_buf(pname, &mut nbuf);
                let mut msg = [0u8; 384];
                let start = name == "ps5_start_payload";
                let status = unsafe {
                    ps5l_cb_payload_action(nptr, start, msg.as_mut_ptr().cast(), msg.len())
                };
                send_tool_text(writer, id_raw, cstr_to_str(&msg), status != 200);
            }
            "ps5_start_title" | "ps5_stop_title" => {
                let Some(tid) = json_get_str(arguments_json, "title_id") else {
                    send_tool_text(writer, id_raw, "Parametro obrigatorio 'title_id' ausente.", true);
                    return;
                };
                let close_running = json_get_bool(arguments_json, "close_running").unwrap_or(false);
                let mut tbuf = [0u8; 32];
                let tptr = to_c_buf(tid, &mut tbuf);
                let mut msg = [0u8; 384];
                let start = name == "ps5_start_title";
                let status = unsafe {
                    ps5l_cb_title_action(
                        tptr,
                        start,
                        close_running,
                        msg.as_mut_ptr().cast(),
                        msg.len(),
                    )
                };
                send_tool_text(writer, id_raw, cstr_to_str(&msg), status != 200);
            }
            _ => send_tool_text(writer, id_raw, "Ferramenta desconhecida.", true),
        }
    }
}

#[no_mangle]
pub unsafe extern "C" fn ps5l_mcp_init(pin_cstr: *const c_char) {
    if pin_cstr.is_null() {
        return;
    }
    let bytes = core::ffi::CStr::from_ptr(pin_cstr).to_bytes();
    if is_valid_pin_bytes(bytes) {
        let mut pin = [0u8; PIN_LEN];
        pin.copy_from_slice(&bytes[..PIN_LEN]);
        MCP_AUTH = AuthGuard::new(pin);
    }
}

/// `method_code`: 0=GET, 1=POST, 2=DELETE, 3=OPTIONS.
#[no_mangle]
pub unsafe extern "C" fn ps5l_mcp_handle(
    method_code: c_int,
    pin_cstr: *const c_char,
    now_ms: i64,
    body_ptr: *const c_char,
    body_len: usize,
    ctx: *mut c_void,
    write_fn: WriteFn,
) {
    let mut writer = CallbackWriter { ctx, write_fn };
    let method = match method_code {
        0 => HttpMethod::Get,
        1 => HttpMethod::Post,
        2 => HttpMethod::Delete,
        3 => HttpMethod::Options,
        _ => {
            send_http_response(
                &mut writer,
                "405 Method Not Allowed",
                "application/json",
                b"{\"ok\":false,\"error\":\"method_not_allowed\"}",
                true,
            );
            return;
        }
    };

    if method == HttpMethod::Options {
        send_cors_preflight(&mut writer);
        return;
    }

    let mut handler = LauncherHandler;
    if method == HttpMethod::Get || method == HttpMethod::Delete {
        handle_mcp_http(method, "", &mut handler, &mut writer);
        return;
    }

    let pin_bytes = if pin_cstr.is_null() {
        &[][..]
    } else {
        core::ffi::CStr::from_ptr(pin_cstr).to_bytes()
    };
    if pin_bytes.is_empty() {
        send_pin_required(&mut writer);
        return;
    }

    let ts = if now_ms > 0 { now_ms as u64 } else { 0 };
    match (*core::ptr::addr_of_mut!(MCP_AUTH)).verify(pin_bytes, ts) {
        AuthOutcome::Accepted => {}
        other => {
            send_auth_failure(&mut writer, other);
            return;
        }
    }

    let body = if body_ptr.is_null() || body_len == 0 {
        ""
    } else {
        let bytes = slice::from_raw_parts(body_ptr.cast::<u8>(), body_len);
        core::str::from_utf8(bytes).unwrap_or("")
    };
    handle_mcp_http(method, body, &mut handler, &mut writer);
}

#[cfg(not(test))]
#[panic_handler]
fn panic(_: &core::panic::PanicInfo<'_>) -> ! {
    extern "C" {
        fn abort() -> !;
    }
    unsafe { abort() }
}
