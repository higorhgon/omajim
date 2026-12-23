mod voice;

use std::collections::HashMap;
use std::ffi::{CStr, CString, c_char, c_void};
use std::path::{Path, PathBuf};
use std::str::FromStr;
use std::sync::{Arc, Mutex};

use base64::Engine as _;
use serde::{Deserialize, Serialize};
use tokio::sync::mpsc;
use whatsapp_rust::download::MediaType;
use whatsapp_rust::features::PresencePolicy;
use whatsapp_rust::media::{DocumentOptions, ImageOptions, document_message, image_message};
use whatsapp_rust::pair::NATIVE_CAMERA_DEEP_LINK_PREFIX;
use whatsapp_rust::pair_code::PairCodeOptions;
use whatsapp_rust::prelude::{
    Bot, BotHandle, Client, Jid, MessageBuilderExt, MessageExt, SendOptions, wa,
};
use whatsapp_rust::store::SqliteStore;
use whatsapp_rust::types::events as wa_events;
use whatsapp_rust::types::message::MessageInfo;
use whatsapp_rust::types::presence::{ChatActivity, PresenceStatus, ReceiptType};
use whatsapp_rust::upload::UploadOptions;
use whatsapp_rust::wacore::download::Downloadable;
use whatsapp_rust::wacore::history_sync::{HistorySyncStream, MAX_DECOMPRESSED};
use whatsapp_rust::wacore::store::DevicePropsOverride;
use whatsapp_rust::wacore_binary::jid::JidExt;
use whatsapp_rust::{MediaRetryResult, MediaReuploadRequest};

pub type EventCallback = extern "C" fn(*mut c_void, *const c_char);

#[derive(Clone)]
struct CallbackSink {
    cb: EventCallback,
    userdata: usize,
    lock: Arc<Mutex<()>>,
}

impl CallbackSink {
    fn emit<T: Serialize>(&self, event: &T) {
        if let Ok(json) = serde_json::to_string(event)
            && let Ok(cstr) = CString::new(json)
        {
            let _guard = self.lock.lock();
            (self.cb)(self.userdata as *mut c_void, cstr.as_ptr());
        }
    }
}

pub struct OmajimWaHandle {
    cmd_tx: mpsc::UnboundedSender<WorkerInput>,
    thread: Option<std::thread::JoinHandle<()>>,
}

#[derive(Debug, Deserialize)]
#[serde(tag = "cmd", rename_all = "snake_case")]
enum Command {
    Start,
    Stop,
    Logout,
    PairPhone {
        phone: String,
    },
    SendText {
        client_id: String,
        chat: String,
        text: String,
        #[serde(default)]
        reply_id: Option<String>,
        #[serde(default)]
        reply_sender: Option<String>,
        #[serde(default)]
        reply_body: Option<String>,
    },
    EditText {
        chat: String,
        message_id: String,
        text: String,
    },
    SendReaction {
        chat: String,
        message_id: String,
        #[serde(default)]
        from_me: bool,
        #[serde(default)]
        sender: Option<String>,
        emoji: String,
    },
    SendFile {
        client_id: String,
        chat: String,
        path: String,
        #[serde(default)]
        caption: Option<String>,
        #[serde(default)]
        is_image: bool,
    },
    DownloadMedia {
        message_id: String,
        chat: String,
        media_json: String,
        dest_path: String,
        #[serde(default)]
        from_me: bool,
        #[serde(default)]
        sender: Option<String>,
    },
    SendTyping {
        chat: String,
        composing: bool,
    },
    MarkRead {
        chat: String,
        message_ids: Vec<String>,
        #[serde(default)]
        sender: Option<String>,
    },
    FetchAvatar {
        jid: String,
        dest_path: String,
    },
    SetPresence {
        available: bool,
    },
    FetchGroupInfo {
        chat: String,
    },
    StartChat {
        phone: String,
    },
    FetchPreview {
        message_id: String,
        chat: String,
        media_json: String,
        dest_path: String,
    },
    MarkPlayed {
        chat: String,
        message_id: String,
        sender: Option<String>,
    },
    PlayVoice {
        id: String,
        path: String,
        speed: f32,
    },
    SeekVoice {
        id: String,
        path: String,
        fraction: f32,
        speed: f32,
    },
    SetVoiceSpeed {
        speed: f32,
    },
    StopVoice,
    AnalyzeVoice {
        id: String,
        chat: String,
        path: String,
    },
}

enum WorkerInput {
    Command(Command),
    WaEvent(Arc<wa_events::Event>),
    Internal(InternalEvent),
    Shutdown,
}

enum InternalEvent {
    PairCodeResult(Result<String, String>),
    Sent {
        client_id: String,
        chat: String,
        id: String,
        stamp: i64,
        error: Option<String>,
    },
    AvatarReady {
        jid: String,
        path: Option<String>,
    },
    MediaDownloaded {
        message_id: String,
        chat: String,
        path: String,
        ok: bool,
        error: Option<String>,
    },
    GroupParticipants {
        chat: String,
        subject: Option<String>,
        participants: Vec<String>,
    },
    ResolvedTarget {
        chat: String,
        target: String,
    },
    LearnedLid {
        lid: String,
        pn: String,
    },
    ChatStarted {
        phone: String,
        jid: Option<String>,
        error: Option<String>,
    },
    GroupOverviews(Vec<(String, String)>),
    PreviewReady {
        message_id: String,
        chat: String,
        path: Option<String>,
    },
    VoiceAnalyzed {
        id: String,
        chat: String,
        seconds: u32,
        waveform: Vec<u8>,
    },
}

#[derive(Debug, Serialize)]
#[serde(tag = "event", rename_all = "snake_case")]
enum OutEvent {
    Status {
        state: String,
        #[serde(skip_serializing_if = "Option::is_none")]
        qr: Option<String>,
        #[serde(skip_serializing_if = "Option::is_none")]
        pair_code: Option<String>,
        #[serde(skip_serializing_if = "Option::is_none")]
        own_jid: Option<String>,
        #[serde(skip_serializing_if = "Option::is_none")]
        own_name: Option<String>,
        #[serde(skip_serializing_if = "Option::is_none")]
        error: Option<String>,
    },
    #[allow(dead_code)]
    Chat {
        jid: String,
        name: String,
        is_group: bool,
        #[serde(skip_serializing_if = "Option::is_none")]
        last_activity: Option<i64>,
        #[serde(skip_serializing_if = "Option::is_none")]
        unread: Option<i64>,
    },
    Contact {
        jid: String,
        name: String,
        is_book: bool,
    },
    Avatar {
        jid: String,
        path: String,
    },
    Message {
        id: String,
        chat: String,
        sender: String,
        sender_name: String,
        outgoing: bool,
        body: String,
        stamp: i64,
        is_group: bool,
        #[serde(skip_serializing_if = "Option::is_none")]
        reply_id: Option<String>,
        #[serde(skip_serializing_if = "Option::is_none")]
        media: Option<MediaInfo>,
        history: bool,
    },
    MessageSent {
        client_id: String,
        id: String,
        chat: String,
        stamp: i64,
    },
    MessageFailed {
        client_id: String,
        chat: String,
        error: String,
    },
    MessageEdited {
        chat: String,
        id: String,
        body: String,
    },
    Reaction {
        chat: String,
        message_id: String,
        sender: String,
        emoji: String,
    },
    Receipt {
        chat: String,
        message_ids: Vec<String>,
        kind: String,
        #[serde(skip_serializing_if = "Option::is_none")]
        until: Option<i64>,
    },
    Typing {
        chat: String,
        sender: String,
        composing: bool,
    },
    Presence {
        jid: String,
        online: bool,
        #[serde(skip_serializing_if = "Option::is_none")]
        last_seen: Option<i64>,
    },
    MediaDownloaded {
        id: String,
        chat: String,
        path: String,
        ok: bool,
        #[serde(skip_serializing_if = "Option::is_none")]
        error: Option<String>,
    },
    GroupParticipants {
        chat: String,
        #[serde(skip_serializing_if = "Option::is_none")]
        subject: Option<String>,
        participants: Vec<String>,
    },
    ChatStarted {
        phone: String,
        #[serde(skip_serializing_if = "Option::is_none")]
        jid: Option<String>,
        #[serde(skip_serializing_if = "Option::is_none")]
        error: Option<String>,
    },
    HistoryBatch {
        contacts: Vec<BatchContact>,
        chats: Vec<BatchChat>,
        messages: Vec<BatchMessage>,
    },
    LidMapping {
        lid: String,
        pn: String,
    },
    PreviewReady {
        id: String,
        chat: String,
        path: String,
    },
    VoiceState {
        id: String,
        state: String,
        position_ms: i64,
        duration_ms: i64,
        speed: f32,
        #[serde(skip_serializing_if = "Option::is_none")]
        waveform: Option<Vec<u8>>,
    },
    VoiceAnalyzed {
        id: String,
        chat: String,
        seconds: u32,
        waveform: Vec<u8>,
    },
    ChatFlags {
        chat: String,
        #[serde(skip_serializing_if = "Option::is_none")]
        muted: Option<bool>,
        #[serde(skip_serializing_if = "Option::is_none")]
        archived: Option<bool>,
    },
}

#[derive(Debug, Serialize)]
struct BatchContact {
    jid: String,
    name: String,
    is_book: bool,
}

#[derive(Debug, Serialize)]
struct BatchChat {
    jid: String,
    name: String,
    is_group: bool,
    #[serde(skip_serializing_if = "Option::is_none")]
    last_activity: Option<i64>,
    #[serde(skip_serializing_if = "Option::is_none")]
    unread: Option<i64>,
    #[serde(skip_serializing_if = "Option::is_none")]
    muted: Option<bool>,
}

#[derive(Debug, Serialize)]
struct BatchMessage {
    id: String,
    chat: String,
    sender: String,
    sender_name: String,
    outgoing: bool,
    body: String,
    stamp: i64,
    is_group: bool,
    #[serde(skip_serializing_if = "Option::is_none")]
    reply_id: Option<String>,
    #[serde(skip_serializing_if = "Option::is_none")]
    media: Option<MediaInfo>,
    history: bool,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
struct MediaInfo {
    kind: String,
    filename: String,
    size: i64,
    mimetype: String,
    media_json: String,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
struct DownloadDescriptor {
    kind: String,
    direct_path: Option<String>,
    url: Option<String>,
    media_key: Option<String>,
    file_sha256: Option<String>,
    file_enc_sha256: Option<String>,
    file_length: Option<u64>,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    thumbnail: Option<String>,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    ptt: Option<bool>,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    seconds: Option<u32>,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    waveform: Option<Vec<u8>>,
}

struct StoredDownloadable {
    media_type: MediaType,
    direct_path: Option<String>,
    media_key: Option<Vec<u8>>,
    file_sha256: Option<Vec<u8>>,
    file_enc_sha256: Option<Vec<u8>>,
    file_length: Option<u64>,
}

impl Downloadable for StoredDownloadable {
    fn direct_path(&self) -> Option<&str> {
        self.direct_path.as_deref()
    }
    fn media_key(&self) -> Option<&[u8]> {
        self.media_key.as_deref()
    }
    fn file_enc_sha256(&self) -> Option<&[u8]> {
        self.file_enc_sha256.as_deref()
    }
    fn file_sha256(&self) -> Option<&[u8]> {
        self.file_sha256.as_deref()
    }
    fn file_length(&self) -> Option<u64> {
        self.file_length
    }
    fn app_info(&self) -> MediaType {
        self.media_type
    }
}

struct BridgeEvents {
    tx: mpsc::UnboundedSender<WorkerInput>,
}

impl wa_events::EventHandler for BridgeEvents {
    fn handle_event(&self, event: Arc<wa_events::Event>) {
        let _ = self.tx.send(WorkerInput::WaEvent(event));
    }
}

struct Worker {
    data_dir: PathBuf,
    device_name: String,
    sink: CallbackSink,
    tx: mpsc::UnboundedSender<WorkerInput>,
    client: Option<Arc<Client>>,
    handle: Option<BotHandle>,
    me_pn: Option<String>,
    me_lid: Option<String>,
    me_name: Option<String>,
    lid_to_pn: HashMap<String, String>,
    pn_to_lid: HashMap<String, String>,
    chat_to_target: HashMap<String, String>,
    target_to_chat: HashMap<String, String>,
    push_names: HashMap<String, String>,
    ephemeral: HashMap<String, u32>,
    read_self_ids: std::collections::HashSet<String>,
    read_self_until: HashMap<String, i64>,
    contacts_resynced: bool,
    preview_sem: Arc<tokio::sync::Semaphore>,
    voice_player: voice::SharedVoicePlayer,
    qr: Option<String>,
    pair_code: Option<String>,
}

impl Worker {
    fn new(
        data_dir: PathBuf,
        device_name: String,
        sink: CallbackSink,
        tx: mpsc::UnboundedSender<WorkerInput>,
    ) -> Self {
        let mut chat_to_target = HashMap::new();
        let mut target_to_chat = HashMap::new();
        if let Ok(raw) = std::fs::read_to_string(data_dir.join("aliases.json"))
            && let Ok(map) = serde_json::from_str::<HashMap<String, String>>(&raw)
        {
            for (c, t) in map {
                target_to_chat.insert(t.clone(), c.clone());
                chat_to_target.insert(c, t);
            }
        }
        let mut lid_to_pn = HashMap::new();
        let mut pn_to_lid = HashMap::new();
        if let Ok(raw) = std::fs::read_to_string(data_dir.join("lids.json"))
            && let Ok(map) = serde_json::from_str::<HashMap<String, String>>(&raw)
        {
            for (l, p) in map {
                pn_to_lid.insert(p.clone(), l.clone());
                lid_to_pn.insert(l, p);
            }
        }
        let voice_sink = sink.clone();
        let voice_player = Arc::new(Mutex::new(voice::VoicePlayer::new(Arc::new(
            move |upd: voice::VoiceUpdate| {
                voice_sink.emit(&OutEvent::VoiceState {
                    id: upd.id,
                    state: upd.state.to_owned(),
                    position_ms: upd.position_ms,
                    duration_ms: upd.duration_ms,
                    speed: upd.speed,
                    waveform: upd.waveform,
                });
            },
        ))));
        Self {
            data_dir,
            device_name,
            sink,
            tx,
            client: None,
            handle: None,
            me_pn: None,
            me_lid: None,
            me_name: None,
            lid_to_pn,
            pn_to_lid,
            chat_to_target,
            target_to_chat,
            push_names: HashMap::new(),
            ephemeral: HashMap::new(),
            read_self_ids: std::collections::HashSet::new(),
            read_self_until: HashMap::new(),
            contacts_resynced: false,
            preview_sem: Arc::new(tokio::sync::Semaphore::new(4)),
            voice_player,
            qr: None,
            pair_code: None,
        }
    }

    fn emit_status(&self, state: &str, error: Option<String>) {
        self.sink.emit(&OutEvent::Status {
            state: state.to_owned(),
            qr: self.qr.clone(),
            pair_code: self.pair_code.clone(),
            own_jid: self.me_pn.clone().or_else(|| self.me_lid.clone()),
            own_name: self.me_name.clone(),
            error,
        });
    }

    fn canonical(&self, jid: &Jid) -> String {
        let base = if jid.is_lid()
            && let Some(pn_user) = self.lid_to_pn.get(jid.user_base())
        {
            format!("{pn_user}@s.whatsapp.net")
        } else {
            jid.to_non_ad().to_string()
        };
        if let Some(chat) = self.target_to_chat.get(&base) {
            return chat.clone();
        }
        base
    }

    fn canonical_str(&self, raw: &str) -> String {
        if let Ok(jid) = Jid::from_str(raw) {
            return self.canonical(&jid);
        }
        raw.to_owned()
    }

    fn learn_lid_user(&mut self, lid_user: &str, pn_user: &str) {
        if !lid_user.is_empty() && !pn_user.is_empty() {
            let changed = self
                .lid_to_pn
                .insert(lid_user.to_owned(), pn_user.to_owned())
                .as_deref()
                != Some(pn_user);
            self.pn_to_lid
                .insert(pn_user.to_owned(), lid_user.to_owned());
            if changed {
                if let Ok(json) = serde_json::to_string(&self.lid_to_pn) {
                    let _ = std::fs::write(self.data_dir.join("lids.json"), json);
                }
                self.sink.emit(&OutEvent::LidMapping {
                    lid: format!("{lid_user}@lid"),
                    pn: format!("{pn_user}@s.whatsapp.net"),
                });
            }
        }
    }

    fn learn_pair(&mut self, a: &Jid, b: &Jid) {
        if a.is_lid() && b.is_pn() {
            self.learn_lid_user(a.user_base(), b.user_base());
        } else if a.is_pn() && b.is_lid() {
            self.learn_lid_user(b.user_base(), a.user_base());
        }
    }

    fn remember_lid_mapping(&mut self, lid: Option<&str>, pn: Option<&str>) {
        if let (Some(lid), Some(pn)) = (lid, pn) {
            if lid.is_empty() || pn.is_empty() {
                return;
            }
            if let (Ok(a), Ok(b)) = (Jid::from_str(lid), Jid::from_str(pn)) {
                self.learn_pair(&a, &b);
                return;
            }
            let lid_user = lid.split('@').next().unwrap_or(lid).split(':').next().unwrap_or(lid);
            let pn_user = pn.split('@').next().unwrap_or(pn).split(':').next().unwrap_or(pn);
            self.learn_lid_user(lid_user, pn_user);
        }
    }

    fn learn_source(&mut self, source: &whatsapp_rust::types::message::MessageSource) {
        if let Some(alt) = &source.sender_alt {
            self.learn_pair(&source.sender, alt);
        }
        if let Some(alt) = &source.recipient_alt {
            let chat = source.recipient.as_ref().unwrap_or(&source.chat);
            self.learn_pair(chat, alt);
        }
    }

    fn is_me(&self, bare: &str) -> bool {
        self.me_pn.as_deref() == Some(bare) || self.me_lid.as_deref() == Some(bare)
    }

    async fn start(&mut self) {
        if self.client.is_some() {
            return;
        }
        if let Err(err) = std::fs::create_dir_all(&self.data_dir) {
            self.emit_status("failed", Some(format!("Could not create data dir: {err}")));
            return;
        }
        let db_path = self.data_dir.join("whatsapp.db");
        let store = match SqliteStore::open(&db_path.to_string_lossy()).await {
            Ok(store) => store,
            Err(err) => {
                self.emit_status("failed", Some(format!("Could not open device store: {err}")));
                return;
            }
        };

        self.emit_status("starting", None);

        let host = gethostname::gethostname();
        let host_str = host.to_string_lossy();
        let os_label = if self.device_name.is_empty() {
            if host_str.is_empty() {
                "Omajim".to_owned()
            } else {
                format!("Omajim ({host_str})")
            }
        } else {
            self.device_name.clone()
        };

        let bot = Bot::builder()
            .with_backend(store)
            .with_presence_policy(PresencePolicy::Manual)
            .with_device_props(
                DevicePropsOverride::new()
                    .with_os(os_label)
                    .with_platform_type(wa::device_props::PlatformType::DESKTOP),
            )
            .with_event_handler(BridgeEvents {
                tx: self.tx.clone(),
            })
            .build()
            .await;

        match bot {
            Ok(bot) => {
                let handle = bot.spawn();
                self.client = Some(handle.client());
                self.handle = Some(handle);
                self.emit_status("connecting", None);
            }
            Err(err) => {
                self.emit_status("failed", Some(format!("Could not start WhatsApp: {err}")));
            }
        }
    }

    async fn stop(&mut self) {
        if let Ok(mut vp) = self.voice_player.lock() {
            vp.stop();
        }
        self.client.take();
        if let Some(handle) = self.handle.take() {
            handle.abort();
        }
        self.qr = None;
        self.pair_code = None;
        self.emit_status("disconnected", None);
    }

    async fn logout(&mut self) {
        if let Some(client) = self.client.take() {
            client.logout().await;
        }
        if let Some(handle) = self.handle.take() {
            handle.abort();
        }
        let db_path = self.data_dir.join("whatsapp.db");
        let _ = std::fs::remove_file(&db_path);
        let _ = std::fs::remove_file(db_path.with_extension("db-wal"));
        let _ = std::fs::remove_file(db_path.with_extension("db-shm"));
        self.qr = None;
        self.pair_code = None;
        self.me_pn = None;
        self.me_lid = None;
        self.me_name = None;
        self.emit_status("logged_out", None);
    }

    async fn handle_command(&mut self, cmd: Command) {
        match cmd {
            Command::Start => self.start().await,
            Command::Stop => self.stop().await,
            Command::Logout => self.logout().await,
            Command::PairPhone { phone } => {
                let Some(client) = self.client.clone() else {
                    self.emit_status("failed", Some("Not connected to WhatsApp yet".to_owned()));
                    return;
                };
                let tx = self.tx.clone();
                tokio::spawn(async move {
                    let result = client
                        .pair_with_code(PairCodeOptions {
                            phone_number: phone,
                            ..Default::default()
                        })
                        .await
                        .map_err(|e| e.to_string());
                    let _ = tx.send(WorkerInput::Internal(InternalEvent::PairCodeResult(result)));
                });
            }
            Command::SendText {
                client_id,
                chat,
                text,
                reply_id,
                reply_sender,
                reply_body,
            } => {
                let Some(client) = self.client.clone() else {
                    self.sink.emit(&OutEvent::MessageFailed {
                        client_id,
                        chat,
                        error: "Not connected".to_owned(),
                    });
                    return;
                };
                let canonical_chat = self.canonical_str(&chat);
                let send_target = self
                    .chat_to_target
                    .get(&canonical_chat)
                    .cloned()
                    .unwrap_or_else(|| canonical_chat.clone());
                let Ok(mut jid) = Jid::from_str(&send_target) else {
                    self.sink.emit(&OutEvent::MessageFailed {
                        client_id,
                        chat,
                        error: "Invalid JID".to_owned(),
                    });
                    return;
                };
                if jid.is_lid()
                    && let Ok(Some(entry)) = client.get_lid_pn_entry(&jid).await
                    && let Ok(pn_jid) = Jid::from_str(&format!("{}@s.whatsapp.net", entry.phone_number))
                {
                    self.learn_lid_user(&entry.lid, &entry.phone_number);
                    jid = pn_jid;
                }
                let msg = if let Some(ref quoted_id) = reply_id {
                    let mut ctx = wa::ContextInfo::default();
                    ctx.stanza_id = Some(quoted_id.clone());
                    if let Some(ref sender) = reply_sender {
                        ctx.participant = Some(sender.clone());
                    }
                    if let Some(ref body) = reply_body {
                        ctx.quoted_message = Some(wa::Message::text(body.clone())).into();
                    }
                    wa::Message::text_with_context(text, ctx)
                } else {
                    wa::Message::text(text)
                };

                let fallback_lid = if jid.is_pn() {
                    self.pn_to_lid
                        .get(jid.user_base())
                        .and_then(|l| Jid::from_str(&format!("{l}@lid")).ok())
                } else {
                    None
                };
                let ephemeral_exp = self.ephemeral.get(&canonical_chat).copied();
                let tx = self.tx.clone();
                let stamp = chrono_unix_now();
                let chat_key = canonical_chat.clone();
                tokio::spawn(async move {
                    let mut id_str = if whatsapp_rust::MessageId::new(&client_id).is_ok() {
                        client_id.clone()
                    } else {
                        client.generate_message_id().to_string()
                    };
                    let make_opts = |id: &str| {
                        let mut options = whatsapp_rust::MessageId::new(id)
                            .ok()
                            .map(|m| SendOptions::default().with_message_id(m))
                            .unwrap_or_default();
                        if let Some(exp) = ephemeral_exp.filter(|&e| e > 0) {
                            options = options.with_ephemeral_expiration(exp);
                        }
                        options
                    };
                    let mut res = client
                        .send(
                            whatsapp_rust::SendRequest::new(&jid, msg.clone())
                                .with_options(make_opts(&id_str)),
                        )
                        .await;
                    if let Err(ref err) = res {
                        let err_str = err.to_string();
                        eprintln!("[omajim-wa] send_text to {jid} failed: {err_str}");
                        if err_str.contains("406") {
                            let (resolved, resolved_lid) = resolve_registered_jid(&client, &jid).await;
                            if let (Some(r_pn), Some(r_lid)) = (&resolved, &resolved_lid)
                                && r_pn.is_pn()
                                && r_lid.is_lid()
                            {
                                let _ = tx.send(WorkerInput::Internal(InternalEvent::LearnedLid {
                                    lid: r_lid.user_base().to_owned(),
                                    pn: r_pn.user_base().to_owned(),
                                }));
                            }
                            let retry_jid = resolved
                                .as_ref()
                                .or(resolved_lid.as_ref())
                                .or(fallback_lid.as_ref())
                                .unwrap_or(&jid);
                            // Use a fresh message ID on retry so WhatsApp never drops it as a duplicate.
                            id_str = client.generate_message_id().to_string();
                            eprintln!("[omajim-wa] retrying send_text to {retry_jid} with id={id_str}");
                            res = client
                                .send(
                                    whatsapp_rust::SendRequest::new(retry_jid, msg)
                                        .with_options(make_opts(&id_str)),
                                )
                                .await;
                            if res.is_ok() && retry_jid != &jid {
                                let _ = tx.send(WorkerInput::Internal(
                                    InternalEvent::ResolvedTarget {
                                        chat: chat_key,
                                        target: retry_jid.to_non_ad().to_string(),
                                    },
                                ));
                            } else if let Err(ref err2) = res {
                                eprintln!("[omajim-wa] retry send_text to {retry_jid} failed: {err2}");
                            }
                        }
                    }
                    let _ = tx.send(WorkerInput::Internal(InternalEvent::Sent {
                        client_id,
                        chat,
                        id: id_str,
                        stamp,
                        error: res.err().map(|e| format!("{e} (jid={jid})")),
                    }));
                });
            }
            Command::EditText {
                chat,
                message_id,
                text,
            } => {
                let (Some(client), Ok(jid)) = (self.client.clone(), Jid::from_str(&chat)) else {
                    return;
                };
                let mut msg = wa::Message::default();
                msg.conversation = Some(text);
                tokio::spawn(async move {
                    let _ = client
                        .edit_message_raw(jid, message_id, msg, whatsapp_rust::EditOptions::default())
                        .await;
                });
            }
            Command::SendReaction {
                chat,
                message_id,
                from_me,
                sender,
                emoji,
            } => {
                let (Some(client), Ok(jid)) = (self.client.clone(), Jid::from_str(&chat)) else {
                    return;
                };
                let mut key = wa::MessageKey::default();
                key.remote_jid = Some(chat);
                key.from_me = Some(from_me);
                key.id = Some(message_id);
                if jid.is_group() && !from_me {
                    key.participant = sender;
                }
                tokio::spawn(async move {
                    let _ = client.send_reaction_raw(jid, key, &emoji).await;
                });
            }
            Command::SendFile {
                client_id,
                chat,
                path,
                caption,
                is_image,
            } => {
                let Some(client) = self.client.clone() else {
                    self.sink.emit(&OutEvent::MessageFailed {
                        client_id,
                        chat,
                        error: "Not connected".to_owned(),
                    });
                    return;
                };
                let Ok(jid) = Jid::from_str(&chat) else {
                    self.sink.emit(&OutEvent::MessageFailed {
                        client_id,
                        chat,
                        error: "Invalid JID".to_owned(),
                    });
                    return;
                };
                let tx = self.tx.clone();
                let stamp = chrono_unix_now();
                tokio::spawn(async move {
                    let result: anyhow::Result<String> = async {
                        let bytes = tokio::fs::read(&path).await?;
                        let file_name = Path::new(&path)
                            .file_name()
                            .map(|n| n.to_string_lossy().into_owned())
                            .unwrap_or_else(|| "file".to_owned());
                        let mime = mime_guess2::from_path(&path)
                            .first_or_octet_stream()
                            .to_string();

                        let mut msg = if is_image || mime.starts_with("image/") {
                            let upload = client
                                .upload(bytes, MediaType::Image, UploadOptions::default())
                                .await?;
                            let mut opts = ImageOptions::default().with_mimetype(mime);
                            if let Some(cap) = caption.filter(|c| !c.is_empty()) {
                                opts = opts.with_caption(cap);
                            }
                            image_message(upload, opts)
                        } else {
                            let upload = client
                                .upload(bytes, MediaType::Document, UploadOptions::default())
                                .await?;
                            let mut opts = DocumentOptions::default()
                                .with_mimetype(mime)
                                .with_file_name(file_name.clone())
                                .with_title(file_name);
                            if let Some(cap) = caption.filter(|c| !c.is_empty()) {
                                opts = opts.with_caption(cap);
                            }
                            document_message(upload, opts)
                        };
                        let msg_id = client.generate_message_id();
                        let id_str = msg_id.to_string();
                        let options = SendOptions::default().with_message_id(msg_id);
                        let _ = &mut msg;
                        client
                            .send(whatsapp_rust::SendRequest::new(&jid, msg).with_options(options))
                            .await?;
                        Ok(id_str)
                    }
                    .await;

                    match result {
                        Ok(id) => {
                            let _ = tx.send(WorkerInput::Internal(InternalEvent::Sent {
                                client_id,
                                chat,
                                id,
                                stamp,
                                error: None,
                            }));
                        }
                        Err(err) => {
                            let _ = tx.send(WorkerInput::Internal(InternalEvent::Sent {
                                client_id,
                                chat,
                                id: String::new(),
                                stamp,
                                error: Some(err.to_string()),
                            }));
                        }
                    }
                });
            }
            Command::DownloadMedia {
                message_id,
                chat,
                media_json,
                dest_path,
                from_me,
                sender,
            } => {
                let Some(client) = self.client.clone() else {
                    self.sink.emit(&OutEvent::MediaDownloaded {
                        id: message_id,
                        chat,
                        path: dest_path,
                        ok: false,
                        error: Some("Not connected".to_owned()),
                    });
                    return;
                };
                let tx = self.tx.clone();
                tokio::spawn(async move {
                    let result: anyhow::Result<()> = async {
                        let desc: DownloadDescriptor = serde_json::from_str(&media_json)?;
                        let media_type = match desc.kind.as_str() {
                            "image" => MediaType::Image,
                            "video" => MediaType::Video,
                            "audio" => MediaType::Audio,
                            "sticker" => MediaType::Sticker,
                            _ => MediaType::Document,
                        };
                        let decode_b64 = |opt: Option<String>| -> Option<Vec<u8>> {
                            opt.and_then(|s| base64::engine::general_purpose::STANDARD.decode(s).ok())
                        };
                        let media_key = decode_b64(desc.media_key);
                        let mut downloadable = StoredDownloadable {
                            media_type,
                            direct_path: desc.direct_path,
                            media_key: media_key.clone(),
                            file_sha256: decode_b64(desc.file_sha256),
                            file_enc_sha256: decode_b64(desc.file_enc_sha256),
                            file_length: desc.file_length,
                        };
                        if let Some(parent) = Path::new(&dest_path).parent() {
                            tokio::fs::create_dir_all(parent).await?;
                        }
                        let tmp = format!("{dest_path}.part");
                        let first_res: anyhow::Result<()> = async {
                            let file = std::fs::File::create(&tmp)?;
                            let writer = client
                                .download_to_writer(&downloadable, file, Default::default())
                                .await?;
                            drop(writer);
                            Ok(())
                        }
                        .await;
                        if let Err(first_err) = first_res {
                            let _ = std::fs::remove_file(&tmp);
                            let err_text = first_err.to_string();
                            let expired = ["403", "404", "410"]
                                .iter()
                                .any(|code| err_text.contains(code));
                            let mut retried = false;
                            if expired
                                && let Ok(chat_jid) = Jid::from_str(&chat)
                                && let Some(ref key_bytes) = media_key
                                && let Ok(key_arr) = <&[u8; 32]>::try_from(key_bytes.as_slice())
                                && let Ok(msg_id) = whatsapp_rust::MessageId::new(&message_id)
                            {
                                let participant = if chat_jid.is_group() {
                                    sender.as_deref().and_then(|s| Jid::from_str(s).ok())
                                } else {
                                    None
                                };
                                if let Ok(target) = whatsapp_rust::MessageRef::new(
                                    &chat_jid,
                                    msg_id,
                                    participant.as_ref(),
                                    from_me,
                                ) {
                                    let req = MediaReuploadRequest {
                                        target,
                                        media_key: key_arr,
                                    };
                                    if let Ok(MediaRetryResult::Success { direct_path }) =
                                        client.media_reupload().request(&req).await
                                    {
                                        downloadable.direct_path = Some(direct_path);
                                        let second_res: anyhow::Result<()> = async {
                                            let file = std::fs::File::create(&tmp)?;
                                            let writer = client
                                                .download_to_writer(&downloadable, file, Default::default())
                                                .await?;
                                            drop(writer);
                                            Ok(())
                                        }
                                        .await;
                                        if second_res.is_ok() {
                                            retried = true;
                                        } else {
                                            let _ = std::fs::remove_file(&tmp);
                                        }
                                    }
                                }
                            }
                            if !retried {
                                if expired {
                                    anyhow::bail!("No longer available on WhatsApp's servers");
                                }
                                return Err(first_err);
                            }
                        }
                        std::fs::rename(&tmp, &dest_path)?;
                        Ok(())
                    }
                    .await;

                    let _ = tx.send(WorkerInput::Internal(InternalEvent::MediaDownloaded {
                        message_id,
                        chat,
                        path: dest_path,
                        ok: result.is_ok(),
                        error: result.err().map(|e| e.to_string()),
                    }));
                });
            }
            Command::SendTyping { chat, composing } => {
                let (Some(client), Ok(jid)) = (self.client.clone(), Jid::from_str(&chat)) else {
                    return;
                };
                tokio::spawn(async move {
                    if composing {
                        let _ = client.chatstate().send_composing(&jid).await;
                    } else {
                        let _ = client.chatstate().send_paused(&jid).await;
                    }
                });
            }
            Command::MarkRead {
                chat,
                message_ids,
                sender,
            } => {
                let (Some(client), Ok(jid)) = (self.client.clone(), Jid::from_str(&chat)) else {
                    return;
                };
                let sender_jid = sender.and_then(|s| Jid::from_str(&s).ok());
                tokio::spawn(async move {
                    let ids: Vec<&str> = message_ids.iter().map(String::as_str).collect();
                    let _ = client.mark_as_read(&jid, sender_jid.as_ref(), &ids).await;
                });
            }
            Command::FetchAvatar { jid: raw_jid, dest_path } => {
                let Some(client) = self.client.clone() else {
                    return;
                };
                let candidates: Vec<Jid> = if self.is_me(&raw_jid) {
                    [self.me_pn.clone(), self.me_lid.clone()]
                        .into_iter()
                        .flatten()
                        .filter_map(|s| Jid::from_str(&s).ok())
                        .collect()
                } else {
                    let target = self
                        .chat_to_target
                        .get(&raw_jid)
                        .cloned()
                        .unwrap_or_else(|| raw_jid.clone());
                    let mut list: Vec<Jid> = Jid::from_str(&target).into_iter().collect();
                    if let Some(lid) = list
                        .first()
                        .filter(|j| j.is_pn())
                        .and_then(|j| self.pn_to_lid.get(j.user_base()))
                        .and_then(|l| Jid::from_str(&format!("{l}@lid")).ok())
                    {
                        list.push(lid);
                    }
                    list
                };
                if candidates.is_empty() {
                    return;
                }
                let tx = self.tx.clone();
                tokio::spawn(async move {
                    let mut found_url: Option<String> = None;
                    'lookup: for jid in &candidates {
                        for size in [
                            whatsapp_rust::ProfilePictureType::Preview,
                            whatsapp_rust::ProfilePictureType::Full,
                        ] {
                            let target = if jid.is_group() {
                                whatsapp_rust::ProfilePictureTarget::Group(jid)
                            } else {
                                whatsapp_rust::ProfilePictureTarget::Contact(jid)
                            };
                            let req = whatsapp_rust::ProfilePictureRequest::new(target, size);
                            if let Ok(Some(pic)) =
                                client.pictures().lookup(req).await.map(|l| l.into_found())
                            {
                                found_url = Some(pic.url);
                                break 'lookup;
                            }
                        }
                    }
                    let saved = if let Some(url) = found_url {
                        let dest = dest_path.clone();
                        tokio::task::spawn_blocking(move || -> Option<String> {
                            let resp = ureq::get(&url).call().ok()?;
                            let bytes = resp.into_body().read_to_vec().ok()?;
                            if let Some(parent) = Path::new(&dest).parent() {
                                let _ = std::fs::create_dir_all(parent);
                            }
                            std::fs::write(&dest, &bytes).ok()?;
                            Some(dest)
                        })
                        .await
                        .ok()
                        .flatten()
                    } else {
                        None
                    };
                    let _ = tx.send(WorkerInput::Internal(InternalEvent::AvatarReady {
                        jid: raw_jid,
                        path: saved,
                    }));
                });
            }
            Command::SetPresence { available } => {
                let Some(client) = self.client.clone() else {
                    return;
                };
                tokio::spawn(async move {
                    let presence = client.presence();
                    if available {
                        let _ = presence.set_available().await;
                    } else {
                        let _ = presence.set_unavailable().await;
                    }
                });
            }
            Command::FetchGroupInfo { chat } => {
                let (Some(client), Ok(jid)) = (self.client.clone(), Jid::from_str(&chat)) else {
                    return;
                };
                let tx = self.tx.clone();
                tokio::spawn(async move {
                    if let Ok(mut meta) = client.groups().fetch_metadata(&jid).await {
                        client.groups().resolve_participant_addresses(&mut meta).await;
                        let mut participants = Vec::with_capacity(meta.participants.len());
                        for p in &meta.participants {
                            if p.jid.is_lid()
                                && let Some(pn) = &p.phone_number
                                && pn.is_pn()
                            {
                                let _ = tx.send(WorkerInput::Internal(InternalEvent::LearnedLid {
                                    lid: p.jid.user_base().to_owned(),
                                    pn: pn.user_base().to_owned(),
                                }));
                            }
                            participants.push(
                                p.phone_number
                                    .as_ref()
                                    .unwrap_or(&p.jid)
                                    .to_non_ad()
                                    .to_string(),
                            );
                        }
                        let _ = tx.send(WorkerInput::Internal(InternalEvent::GroupParticipants {
                            chat,
                            subject: meta.subject.filter(|s| !s.is_empty()),
                            participants,
                        }));
                    }
                });
            }
            Command::FetchPreview {
                message_id,
                chat,
                media_json,
                dest_path,
            } => {
                let Some(client) = self.client.clone() else {
                    return;
                };
                let tx = self.tx.clone();
                let sem = self.preview_sem.clone();
                tokio::spawn(async move {
                    let _permit = sem.acquire_owned().await.ok();
                    let result: anyhow::Result<()> = async {
                        let desc: DownloadDescriptor = serde_json::from_str(&media_json)?;
                        let media_type = match desc.kind.as_str() {
                            "image" => MediaType::Image,
                            "sticker" => MediaType::Sticker,
                            _ => anyhow::bail!("unsupported preview kind"),
                        };
                        let decode_b64 = |opt: Option<String>| -> Option<Vec<u8>> {
                            opt.and_then(|s| base64::engine::general_purpose::STANDARD.decode(s).ok())
                        };
                        let downloadable = StoredDownloadable {
                            media_type,
                            direct_path: desc.direct_path,
                            media_key: decode_b64(desc.media_key),
                            file_sha256: decode_b64(desc.file_sha256),
                            file_enc_sha256: decode_b64(desc.file_enc_sha256),
                            file_length: desc.file_length,
                        };
                        if let Some(parent) = Path::new(&dest_path).parent() {
                            tokio::fs::create_dir_all(parent).await?;
                        }
                        let tmp = format!("{dest_path}.part");
                        let file = std::fs::File::create(&tmp)?;
                        let writer = client
                            .download_to_writer(&downloadable, file, Default::default())
                            .await?;
                        drop(writer);
                        std::fs::rename(&tmp, &dest_path)?;
                        Ok(())
                    }
                    .await;
                    let _ = tx.send(WorkerInput::Internal(InternalEvent::PreviewReady {
                        message_id,
                        chat,
                        path: result.ok().map(|_| dest_path),
                    }));
                });
            }
            Command::MarkPlayed {
                chat,
                message_id,
                sender,
            } => {
                let (Some(client), Ok(jid)) = (self.client.clone(), Jid::from_str(&chat)) else {
                    return;
                };
                let sender_jid = sender.and_then(|s| Jid::from_str(&s).ok());
                tokio::spawn(async move {
                    let ids = [message_id.as_str()];
                    let _ = client.mark_as_played(&jid, sender_jid.as_ref(), &ids).await;
                });
            }
            Command::PlayVoice { id, path, speed } => {
                let player = self.voice_player.clone();
                let sink = self.sink.clone();
                tokio::task::spawn_blocking(move || {
                    if let Ok(mut vp) = player.lock()
                        && let Err(err) = vp.toggle(&id, Path::new(&path), speed)
                    {
                        eprintln!("[omajim-wa] voice toggle failed: {err}");
                        sink.emit(&OutEvent::VoiceState {
                            id,
                            state: "idle".to_owned(),
                            position_ms: 0,
                            duration_ms: 0,
                            speed,
                            waveform: None,
                        });
                    }
                });
            }
            Command::SeekVoice {
                id,
                path,
                fraction,
                speed,
            } => {
                let player = self.voice_player.clone();
                tokio::task::spawn_blocking(move || {
                    if let Ok(mut vp) = player.lock()
                        && let Err(err) = vp.seek(&id, Path::new(&path), fraction, speed)
                    {
                        eprintln!("[omajim-wa] voice seek failed: {err}");
                    }
                });
            }
            Command::SetVoiceSpeed { speed } => {
                let player = self.voice_player.clone();
                tokio::task::spawn_blocking(move || {
                    if let Ok(mut vp) = player.lock() {
                        let _ = vp.set_speed(speed);
                    }
                });
            }
            Command::StopVoice => {
                let player = self.voice_player.clone();
                tokio::task::spawn_blocking(move || {
                    if let Ok(mut vp) = player.lock() {
                        vp.stop();
                    }
                });
            }
            Command::AnalyzeVoice { id, chat, path } => {
                let tx = self.tx.clone();
                tokio::task::spawn_blocking(move || {
                    if let Some((seconds, waveform)) = voice::analyze_file(Path::new(&path)) {
                        let _ = tx.send(WorkerInput::Internal(InternalEvent::VoiceAnalyzed {
                            id,
                            chat,
                            seconds,
                            waveform,
                        }));
                    }
                });
            }
            Command::StartChat { phone } => {
                let Some(client) = self.client.clone() else {
                    self.sink.emit(&OutEvent::ChatStarted {
                        phone,
                        jid: None,
                        error: Some("Not connected to WhatsApp".to_owned()),
                    });
                    return;
                };
                let digits: String = phone.chars().filter(|c| c.is_ascii_digit()).collect();
                if digits.len() < 8 {
                    self.sink.emit(&OutEvent::ChatStarted {
                        phone,
                        jid: None,
                        error: Some("Enter the full phone number with country code.".to_owned()),
                    });
                    return;
                }
                let tx = self.tx.clone();
                tokio::spawn(async move {
                    let probe = Jid::pn(&digits);
                    let (resolved, resolved_lid) = resolve_registered_jid(&client, &probe).await;
                    if let (Some(r_pn), Some(r_lid)) = (&resolved, &resolved_lid)
                        && r_pn.is_pn()
                        && r_lid.is_lid()
                    {
                        let _ = tx.send(WorkerInput::Internal(InternalEvent::LearnedLid {
                            lid: r_lid.user_base().to_owned(),
                            pn: r_pn.user_base().to_owned(),
                        }));
                    }
                    match resolved {
                        Some(jid) => {
                            let _ = tx.send(WorkerInput::Internal(InternalEvent::ChatStarted {
                                phone,
                                jid: Some(jid.to_non_ad().to_string()),
                                error: None,
                            }));
                        }
                        None => {
                            let _ = tx.send(WorkerInput::Internal(InternalEvent::ChatStarted {
                                phone,
                                jid: None,
                                error: Some("This number is not registered on WhatsApp.".to_owned()),
                            }));
                        }
                    }
                });
            }
        }
    }

    fn handle_internal(&mut self, ev: InternalEvent) {
        match ev {
            InternalEvent::PairCodeResult(Ok(code)) => {
                self.pair_code = Some(code);
                self.emit_status("unlinked", None);
            }
            InternalEvent::PairCodeResult(Err(err)) => {
                self.pair_code = None;
                self.emit_status("unlinked", Some(err));
            }
            InternalEvent::Sent {
                client_id,
                chat,
                id,
                stamp,
                error,
            } => {
                if let Some(error) = error {
                    self.sink.emit(&OutEvent::MessageFailed {
                        client_id,
                        chat,
                        error,
                    });
                } else {
                    self.sink.emit(&OutEvent::MessageSent {
                        client_id,
                        id,
                        chat,
                        stamp,
                    });
                }
            }
            InternalEvent::AvatarReady { jid, path } => {
                if let Some(path) = path {
                    self.sink.emit(&OutEvent::Avatar { jid, path });
                }
            }
            InternalEvent::MediaDownloaded {
                message_id,
                chat,
                path,
                ok,
                error,
            } => {
                self.sink.emit(&OutEvent::MediaDownloaded {
                    id: message_id,
                    chat,
                    path,
                    ok,
                    error,
                });
            }
            InternalEvent::GroupParticipants {
                chat,
                subject,
                participants,
            } => {
                self.sink.emit(&OutEvent::GroupParticipants {
                    chat,
                    subject,
                    participants,
                });
            }
            InternalEvent::ResolvedTarget { chat, target } => {
                self.chat_to_target.insert(chat.clone(), target.clone());
                self.target_to_chat.insert(target, chat);
                if let Ok(json) = serde_json::to_string(&self.chat_to_target) {
                    let _ = std::fs::write(self.data_dir.join("aliases.json"), json);
                }
            }
            InternalEvent::LearnedLid { lid, pn } => {
                self.learn_lid_user(&lid, &pn);
            }
            InternalEvent::ChatStarted { phone, jid, error } => {
                self.sink.emit(&OutEvent::ChatStarted { phone, jid, error });
            }
            InternalEvent::GroupOverviews(groups) => {
                for (jid, name) in groups {
                    self.sink.emit(&OutEvent::Contact {
                        jid,
                        name,
                        is_book: true,
                    });
                }
            }
            InternalEvent::PreviewReady {
                message_id,
                chat,
                path,
            } => {
                self.sink.emit(&OutEvent::PreviewReady {
                    id: message_id,
                    chat,
                    path: path.unwrap_or_default(),
                });
            }
            InternalEvent::VoiceAnalyzed {
                id,
                chat,
                seconds,
                waveform,
            } => {
                self.sink.emit(&OutEvent::VoiceAnalyzed {
                    id,
                    chat,
                    seconds,
                    waveform,
                });
            }
        }
    }

    async fn handle_wa_event(&mut self, event: Arc<wa_events::Event>) {
        use wa_events::Event as E;
        match &*event {
            E::PairingQrCode(qr) => {
                self.qr = Some(format!("{NATIVE_CAMERA_DEEP_LINK_PREFIX}{}", qr.code));
                self.emit_status("unlinked", None);
            }
            E::PairingCode(code) => {
                self.pair_code = Some(code.code.clone());
                self.emit_status("unlinked", None);
            }
            E::PairingCodeError(err) => {
                self.pair_code = None;
                self.emit_status("unlinked", Some(err.error.clone()));
            }
            E::PairingQrCodesExhausted(exhausted) => {
                self.qr = None;
                self.emit_status("unlinked", None);
                if exhausted.disconnected
                    && let Some(client) = self.client.clone()
                {
                    tokio::spawn(async move { client.reconnect_immediately().await });
                }
            }
            E::PairSuccess(pair) => {
                self.qr = None;
                self.pair_code = None;
                self.me_pn = Some(pair.id.to_non_ad().to_string());
                self.me_lid = Some(pair.lid.to_non_ad().to_string());
                self.remember_lid_mapping(self.me_lid.clone().as_deref(), self.me_pn.clone().as_deref());
                self.emit_status("connecting", None);
            }
            E::Connected(_) => {
                if let Some(client) = &self.client {
                    if let Some(pn) = client.pn() {
                        self.me_pn = Some(pn.to_non_ad().to_string());
                    }
                    if let Some(lid) = client.lid() {
                        self.me_lid = Some(lid.to_non_ad().to_string());
                    }
                    let push = client.push_name();
                    if !push.is_empty() {
                        self.me_name = Some(push);
                    }
                    self.remember_lid_mapping(
                        self.me_lid.clone().as_deref(),
                        self.me_pn.clone().as_deref(),
                    );
                }
                self.qr = None;
                self.pair_code = None;
                self.emit_status("connected", None);
                for (lid_user, pn_user) in &self.lid_to_pn {
                    self.sink.emit(&OutEvent::LidMapping {
                        lid: format!("{lid_user}@lid"),
                        pn: format!("{pn_user}@s.whatsapp.net"),
                    });
                }
                if !self.contacts_resynced
                    && let Some(client) = self.client.clone()
                {
                    self.contacts_resynced = true;
                    let tx = self.tx.clone();
                    tokio::spawn(async move {
                        let _ = client
                            .resync_app_state(
                                [
                                    whatsapp_rust::WAPatchName::CriticalUnblockLow,
                                    whatsapp_rust::WAPatchName::RegularLow,
                                    whatsapp_rust::WAPatchName::RegularHigh,
                                ],
                                whatsapp_rust::AppStateResyncMode::Snapshot,
                            )
                            .await;
                        if let Ok(groups) = client.groups().list_participating().await {
                            let named: Vec<(String, String)> = groups
                                .into_iter()
                                .filter_map(|g| {
                                    let subj = g.subject.filter(|s| !s.is_empty())?;
                                    Some((g.id.to_non_ad().to_string(), subj))
                                })
                                .collect();
                            if !named.is_empty() {
                                let _ = tx.send(WorkerInput::Internal(
                                    InternalEvent::GroupOverviews(named),
                                ));
                            }
                        }
                    });
                }
            }
            E::Disconnected(d) => {
                self.emit_status("disconnected", Some(d.reason.to_string()));
            }
            E::LoggedOut(_) => {
                self.logout().await;
            }
            E::ConnectFailure(f) => {
                self.emit_status(
                    "disconnected",
                    Some(format!("Connection failed: {:?}", f.reason)),
                );
            }
            E::Messages(batch) => {
                for inbound in batch.messages.iter() {
                    self.ingest_live(&inbound.message, &inbound.info);
                }
            }
            E::Receipt(receipt) => {
                self.learn_source(&receipt.source);
                if receipt.source.chat.is_lid()
                    && !self.lid_to_pn.contains_key(receipt.source.chat.user_base())
                    && let Some(client) = self.client.clone()
                    && let Ok(Some(entry)) = client.get_lid_pn_entry(&receipt.source.chat).await
                {
                    self.learn_lid_user(&entry.lid, &entry.phone_number);
                }
                let chat = self.canonical(&receipt.source.chat);
                let kind = match receipt.r#type {
                    ReceiptType::Delivered | ReceiptType::Inactive => Some("delivered"),
                    ReceiptType::Read | ReceiptType::Played => Some("read"),
                    ReceiptType::ReadSelf => {
                        for id in &receipt.message_ids {
                            self.read_self_ids.insert(id.to_string());
                        }
                        Some("read_self")
                    }
                    ReceiptType::PlayedSelf => {
                        for id in &receipt.message_ids {
                            self.read_self_ids.insert(id.to_string());
                        }
                        Some("played_self")
                    }
                    _ => None,
                };
                if let Some(kind) = kind {
                    self.sink.emit(&OutEvent::Receipt {
                        chat,
                        message_ids: receipt.message_ids.iter().map(|id| id.to_string()).collect(),
                        kind: kind.to_owned(),
                        until: None,
                    });
                }
            }
            E::MarkChatAsReadUpdate(update) => {
                if update.jid.is_lid()
                    && !self.lid_to_pn.contains_key(update.jid.user_base())
                    && let Some(client) = self.client.clone()
                    && let Ok(Some(entry)) = client.get_lid_pn_entry(&update.jid).await
                {
                    self.learn_lid_user(&entry.lid, &entry.phone_number);
                }
                let chat = self.canonical(&update.jid);
                if update.action.read.unwrap_or(true) {
                    let through = update
                        .action
                        .message_range
                        .as_option()
                        .and_then(|r| r.last_message_timestamp)
                        .map(|ts| normalize_unix_ts(ts.max(0) as u64))
                        .unwrap_or_else(|| update.timestamp.timestamp());
                    if through > 0 {
                        self.read_self_until
                            .entry(chat.clone())
                            .and_modify(|t| *t = (*t).max(through))
                            .or_insert(through);
                    }
                    self.sink.emit(&OutEvent::Receipt {
                        chat,
                        message_ids: Vec::new(),
                        kind: "read_self".to_owned(),
                        until: (through > 0).then_some(through),
                    });
                }
            }
            E::MuteUpdate(update) => {
                if update.jid.is_lid()
                    && !self.lid_to_pn.contains_key(update.jid.user_base())
                    && let Some(client) = self.client.clone()
                    && let Ok(Some(entry)) = client.get_lid_pn_entry(&update.jid).await
                {
                    self.learn_lid_user(&entry.lid, &entry.phone_number);
                }
                let chat = self.canonical(&update.jid);
                if chat.ends_with("@newsletter") {
                    return;
                }
                let now = std::time::SystemTime::now()
                    .duration_since(std::time::UNIX_EPOCH)
                    .map(|d| d.as_secs() as i64)
                    .unwrap_or(0);
                let muted = if update.action.muted.unwrap_or(false) {
                    let raw = update.action.mute_end_timestamp.unwrap_or(0);
                    let until = if raw > 100_000_000_000 {
                        raw / 1000
                    } else {
                        raw.max(0)
                    };
                    until == 0 || until > now
                } else {
                    false
                };
                self.sink.emit(&OutEvent::ChatFlags {
                    chat,
                    muted: Some(muted),
                    archived: None,
                });
            }
            E::ArchiveUpdate(update) => {
                if update.jid.is_lid()
                    && !self.lid_to_pn.contains_key(update.jid.user_base())
                    && let Some(client) = self.client.clone()
                    && let Ok(Some(entry)) = client.get_lid_pn_entry(&update.jid).await
                {
                    self.learn_lid_user(&entry.lid, &entry.phone_number);
                }
                let chat = self.canonical(&update.jid);
                self.sink.emit(&OutEvent::ChatFlags {
                    chat,
                    muted: None,
                    archived: Some(update.action.archived.unwrap_or(false)),
                });
            }
            E::ChatPresence(p) => {
                let sender = self.canonical(&p.source.sender);
                if self.is_me(&sender) {
                    return;
                }
                let chat = self.canonical(&p.source.chat);
                self.sink.emit(&OutEvent::Typing {
                    chat,
                    sender,
                    composing: matches!(p.state, ChatActivity::Typing | ChatActivity::RecordingAudio),
                });
            }
            E::Presence(p) => {
                self.sink.emit(&OutEvent::Presence {
                    jid: self.canonical(&p.from),
                    online: p.status != PresenceStatus::Unavailable,
                    last_seen: p.last_seen.map(|t| t.timestamp()),
                });
            }
            E::ContactUpdate(update) => {
                self.remember_lid_mapping(
                    update.action.lid_jid.as_deref(),
                    update.action.pn_jid.as_deref(),
                );
                if update.jid.is_lid() {
                    self.remember_lid_mapping(
                        Some(&update.jid.to_non_ad().to_string()),
                        update.action.pn_jid.as_deref(),
                    );
                } else if update.jid.is_pn() {
                    self.remember_lid_mapping(
                        update.action.lid_jid.as_deref(),
                        Some(&update.jid.to_non_ad().to_string()),
                    );
                }
                if update.jid.is_lid()
                    && !self.lid_to_pn.contains_key(update.jid.user_base())
                    && let Some(client) = self.client.clone()
                    && let Ok(Some(entry)) = client.get_lid_pn_entry(&update.jid).await
                {
                    self.learn_lid_user(&entry.lid, &entry.phone_number);
                }
                let jid = self.canonical(&update.jid);
                if let Some(name) = update
                    .action
                    .full_name
                    .as_deref()
                    .filter(|s| is_usable_name(s))
                    .or_else(|| update.action.first_name.as_deref().filter(|s| is_usable_name(s)))
                {
                    self.sink.emit(&OutEvent::Contact {
                        jid,
                        name: name.to_owned(),
                        is_book: true,
                    });
                }
            }
            E::HistorySync(lazy) => {
                self.ingest_history(lazy).await;
            }
            _ => {}
        }
    }

    fn ingest_live(&mut self, message: &wa::Message, info: &MessageInfo) {
        self.learn_source(&info.source);
        if info.source.chat.is_status_broadcast() || info.source.chat.server == "newsletter" {
            return;
        }
        let chat = self.canonical(&info.source.chat);
        if let Some(exp) = message.get_base_message().get_ephemeral_expiration() {
            self.ephemeral.insert(chat.clone(), exp);
        }
        let sender = self.canonical(&info.source.sender);
        let outgoing = info.source.is_from_me || self.is_me(&sender);
        if !outgoing && is_usable_name(&info.push_name) {
            self.push_names.insert(sender.clone(), info.push_name.to_string());
            self.sink.emit(&OutEvent::Contact {
                jid: sender.clone(),
                name: format!("~{}", info.push_name),
                is_book: false,
            });
        }
        let stamp = info.timestamp.timestamp();
        let is_group = info.source.chat.is_group();
        if outgoing {
            self.read_self_until
                .entry(chat.clone())
                .and_modify(|t| *t = (*t).max(stamp))
                .or_insert(stamp);
        }
        let already_read = !outgoing
            && (self.read_self_ids.contains(info.id.as_str())
                || self
                    .read_self_until
                    .get(&chat)
                    .is_some_and(|&until| stamp <= until));

        self.emit_parsed_message(
            &info.id,
            &chat,
            &sender,
            &info.push_name,
            outgoing,
            stamp,
            is_group,
            message,
            already_read,
        );
    }

    async fn ingest_history(&mut self, lazy: &wa_events::LazyHistorySync) {
        let compressed = lazy.compressed_bytes().clone();
        let parsed = tokio::task::spawn_blocking(
            move || -> anyhow::Result<(Vec<wa::Conversation>, wa::HistorySync)> {
                let mut stream = HistorySyncStream::new(&compressed, MAX_DECOMPRESSED);
                let mut conversations = Vec::new();
                while let Some(conv) = stream.next_conversation()? {
                    conversations.push(conv);
                }
                let remainder = stream.remainder()?;
                Ok((conversations, remainder))
            },
        )
        .await;

        let Ok(Ok((conversations, sync))) = parsed else {
            return;
        };

        for mapping in &sync.phone_number_to_lid_mappings {
            self.remember_lid_mapping(mapping.lid_jid.as_deref(), mapping.pn_jid.as_deref());
        }
        for conv in &conversations {
            self.remember_lid_mapping(conv.lid_jid.as_deref(), conv.pn_jid.as_deref());
        }
        // Resolve any @lid conversation or participant JIDs from whatsapp-rust's device store cache.
        if let Some(client) = self.client.clone() {
            let mut unknown_lids = std::collections::HashSet::new();
            for conv in &conversations {
                if let Ok(j) = Jid::from_str(&conv.id)
                    && j.is_lid()
                    && !self.lid_to_pn.contains_key(j.user_base())
                {
                    unknown_lids.insert(j.to_non_ad());
                }
                for hm in &conv.messages {
                    if let Some(web) = hm.message.as_option() {
                        let raw = web.key.participant.as_deref().or(web.participant.as_deref());
                        if let Some(raw) = raw
                            && let Ok(j) = Jid::from_str(raw)
                            && j.is_lid()
                            && !self.lid_to_pn.contains_key(j.user_base())
                        {
                            unknown_lids.insert(j.to_non_ad());
                        }
                    }
                }
            }
            for lid_jid in unknown_lids {
                if let Ok(Some(entry)) = client.get_lid_pn_entry(&lid_jid).await {
                    self.learn_lid_user(&entry.lid, &entry.phone_number);
                }
            }
        }

        let mut batch_contacts = Vec::new();
        let mut batch_chats = Vec::new();
        let mut batch_messages = Vec::new();

        for push in &sync.pushnames {
            if let (Some(id), Some(name)) = (push.id.as_deref(), push.pushname.as_deref())
                && is_usable_name(name)
            {
                let jid = if id.contains('@') {
                    self.canonical_str(id)
                } else if let Some(pn) = self.lid_to_pn.get(id) {
                    format!("{pn}@s.whatsapp.net")
                } else {
                    format!("{id}@s.whatsapp.net")
                };
                self.push_names.insert(jid.clone(), name.to_owned());
                batch_contacts.push(BatchContact {
                    jid,
                    name: format!("~{name}"),
                    is_book: false,
                });
            }
        }

        for conv in &conversations {
            let raw_id = conv.id.as_str();
            if raw_id.is_empty()
                || raw_id == "status@broadcast"
                || raw_id.ends_with("@broadcast")
                || raw_id.ends_with("@newsletter")
                || conv.archived.unwrap_or(false)
            {
                continue;
            }
            let chat = self.canonical_str(raw_id);
            if let Some(exp) = conv.ephemeral_expiration {
                self.ephemeral.insert(chat.clone(), exp);
            }
            let is_group = chat.ends_with("@g.us");
            let name = conv
                .name
                .as_deref()
                .filter(|s| is_usable_name(s))
                .or_else(|| conv.display_name.as_deref().filter(|s| is_usable_name(s)))
                .unwrap_or("")
                .to_owned();

            let mut ordered_msgs: Vec<(&wa::WebMessageInfo, i64)> = Vec::new();
            for hm in &conv.messages {
                if let Some(web) = hm.message.as_option() {
                    let ts = normalize_unix_ts(web.message_timestamp.unwrap_or(0));
                    ordered_msgs.push((web, ts));
                }
            }
            ordered_msgs.sort_by_key(|(_, ts)| *ts);

            let mut last_msg_ts: i64 = 0;
            let mut conv_messages = Vec::new();
            for (web, stamp) in ordered_msgs {
                let key = &web.key;
                let id = key.id.as_deref().unwrap_or_default();
                if id.is_empty() {
                    continue;
                }
                let outgoing = key.from_me.unwrap_or(false);
                let sender_raw = key
                    .participant
                    .as_deref()
                    .or(web.participant.as_deref())
                    .unwrap_or(if outgoing {
                        self.me_pn.as_deref().unwrap_or("")
                    } else {
                        chat.as_str()
                    });
                let sender = self.canonical_str(sender_raw);
                let web_push = web.push_name.as_deref().filter(|s| is_usable_name(s)).unwrap_or("");
                if !outgoing && !web_push.is_empty() {
                    self.push_names.insert(sender.clone(), web_push.to_owned());
                }
                let sender_name = if !web_push.is_empty() {
                    web_push
                } else {
                    self.push_names.get(&sender).map(String::as_str).unwrap_or("")
                };
                if let Some(raw_msg) = web.message.as_option() {
                    let message = raw_msg.get_base_message();
                    if message.reaction_message.is_set() || message.protocol_message.is_set() {
                        self.emit_parsed_message(
                            id, &chat, &sender, sender_name, outgoing, stamp, is_group, raw_msg, true,
                        );
                        continue;
                    }
                    let reply_id = extract_reply_id(message);
                    let media = extract_media(message);
                    let body = extract_text(message);
                    if body.is_empty() && media.is_none() {
                        continue;
                    }
                    if stamp > last_msg_ts {
                        last_msg_ts = stamp;
                    }
                    conv_messages.push(BatchMessage {
                        id: id.to_owned(),
                        chat: chat.clone(),
                        sender,
                        sender_name: sender_name.to_owned(),
                        outgoing,
                        body,
                        stamp,
                        is_group,
                        reply_id,
                        media,
                        history: true,
                    });
                }
            }

            if conv_messages.is_empty() && name.is_empty() {
                continue;
            }
            let last_activity = if conv_messages.is_empty() {
                None
            } else {
                let ts = last_msg_ts
                    .max(normalize_unix_ts(conv.conversation_timestamp.unwrap_or(0)))
                    .max(normalize_unix_ts(conv.last_msg_timestamp.unwrap_or(0)));
                (ts > 0).then_some(ts)
            };
            let now_ts = std::time::SystemTime::now()
                .duration_since(std::time::UNIX_EPOCH)
                .map(|d| d.as_secs() as i64)
                .unwrap_or(0);
            let muted = conv.mute_end_time.map(|end| {
                if end == 0 {
                    false
                } else {
                    let raw = end as i64;
                    let until = if raw > 100_000_000_000 {
                        raw / 1000
                    } else {
                        raw.max(0)
                    };
                    until == 0 || until > now_ts
                }
            });
            batch_chats.push(BatchChat {
                jid: chat.clone(),
                name,
                is_group,
                last_activity,
                unread: if conv_messages.is_empty() {
                    None
                } else {
                    conv.unread_count.map(|u| u as i64)
                },
                muted,
            });
            batch_messages.extend(conv_messages);
        }

        if !batch_contacts.is_empty() || !batch_chats.is_empty() || !batch_messages.is_empty() {
            self.sink.emit(&OutEvent::HistoryBatch {
                contacts: batch_contacts,
                chats: batch_chats,
                messages: batch_messages,
            });
        }
    }

    #[allow(clippy::too_many_arguments)]
    fn emit_parsed_message(
        &self,
        id: &str,
        chat: &str,
        sender: &str,
        sender_name: &str,
        outgoing: bool,
        stamp: i64,
        is_group: bool,
        raw_message: &wa::Message,
        history: bool,
    ) {
        let message = raw_message.get_base_message();

        // Reaction message
        if let Some(rx) = message.reaction_message.as_option() {
            if let Some(key) = rx.key.as_option()
                && let Some(target_id) = key.id.as_deref()
            {
                let emoji = rx.text.as_deref().unwrap_or("").to_owned();
                self.sink.emit(&OutEvent::Reaction {
                    chat: chat.to_owned(),
                    message_id: target_id.to_owned(),
                    sender: sender.to_owned(),
                    emoji,
                });
            }
            return;
        }

        // Edited message (protocol message)
        if let Some(proto) = message.protocol_message.as_option() {
            if let Some(edited) = proto.edited_message.as_option()
                && let Some(key) = proto.key.as_option()
                && let Some(target_id) = key.id.as_deref()
            {
                let inner = edited.get_base_message();
                let new_body = extract_text(inner);
                if !new_body.is_empty() {
                    self.sink.emit(&OutEvent::MessageEdited {
                        chat: chat.to_owned(),
                        id: target_id.to_owned(),
                        body: new_body,
                    });
                }
            }
            return;
        }

        let reply_id = extract_reply_id(message);
        let media = extract_media(message);
        let body = extract_text(message);

        if body.is_empty() && media.is_none() {
            return;
        }

        self.sink.emit(&OutEvent::Message {
            id: id.to_owned(),
            chat: chat.to_owned(),
            sender: sender.to_owned(),
            sender_name: sender_name.to_owned(),
            outgoing,
            body,
            stamp,
            is_group,
            reply_id,
            media,
            history,
        });
    }
}

fn extract_vcard_phones(vcard: &str) -> Vec<String> {
    let mut phones = Vec::new();
    for line in vcard.lines() {
        let trimmed = line.trim();
        let upper = trimmed.to_ascii_uppercase();
        if upper.starts_with("TEL") || upper.contains(".TEL") {
            if let Some((_, val)) = trimmed.split_once(':') {
                let phone = val.trim();
                if !phone.is_empty() && !phones.iter().any(|p| p == phone) {
                    phones.push(phone.to_owned());
                }
            }
        }
    }
    phones
}

fn format_contact_card(display_name: Option<&str>, vcard: Option<&str>) -> String {
    let name = display_name
        .map(str::trim)
        .filter(|s| !s.is_empty())
        .unwrap_or("Contato");
    let phones = vcard.map(extract_vcard_phones).unwrap_or_default();
    if phones.is_empty() {
        format!("👤 {name}")
    } else {
        format!("👤 {name}\n{}", phones.join("\n"))
    }
}

fn extract_text(msg: &wa::Message) -> String {
    if let Some(text) = msg.conversation.as_deref()
        && !text.is_empty()
    {
        return text.to_owned();
    }
    if let Some(ext) = msg.extended_text_message.as_option()
        && let Some(text) = ext.text.as_deref()
        && !text.is_empty()
    {
        return text.to_owned();
    }
    if let Some(img) = msg.image_message.as_option()
        && let Some(cap) = img.caption.as_deref()
        && !cap.is_empty()
    {
        return cap.to_owned();
    }
    if let Some(vid) = msg
        .video_message
        .as_option()
        .or(msg.ptv_message.as_option())
        && let Some(cap) = vid.caption.as_deref()
        && !cap.is_empty()
    {
        return cap.to_owned();
    }
    if let Some(doc) = msg.document_message.as_option()
        && let Some(cap) = doc.caption.as_deref()
        && !cap.is_empty()
    {
        return cap.to_owned();
    }
    if let Some(contact) = msg.contact_message.as_option() {
        return format_contact_card(contact.display_name.as_deref(), contact.vcard.as_deref());
    }
    if let Some(contacts) = msg.contacts_array_message.as_option() {
        let mut parts = Vec::new();
        for c in &contacts.contacts {
            parts.push(format_contact_card(c.display_name.as_deref(), c.vcard.as_deref()));
        }
        if !parts.is_empty() {
            return parts.join("\n\n");
        }
        let name = contacts
            .display_name
            .as_deref()
            .filter(|s| !s.is_empty())
            .unwrap_or("Contatos");
        return format!("👤 {name}");
    }
    if let Some(loc) = msg.location_message.as_option() {
        let lat = loc.degrees_latitude.unwrap_or(0.0);
        let lon = loc.degrees_longitude.unwrap_or(0.0);
        let mut lines = Vec::new();
        if let Some(name) = loc.name.as_deref().filter(|s| !s.is_empty()) {
            lines.push(format!("📍 {name}"));
        } else {
            lines.push("📍 Localização".to_owned());
        }
        if let Some(addr) = loc.address.as_deref().filter(|s| !s.is_empty()) {
            lines.push(addr.to_owned());
        }
        if lat != 0.0 || lon != 0.0 {
            lines.push(format!("https://maps.google.com/?q={lat},{lon}"));
        }
        return lines.join("\n");
    }
    if let Some(live) = msg.live_location_message.as_option() {
        let lat = live.degrees_latitude.unwrap_or(0.0);
        let lon = live.degrees_longitude.unwrap_or(0.0);
        let mut lines = vec!["📍 Localização em tempo real".to_owned()];
        if let Some(cap) = live.caption.as_deref().filter(|s| !s.is_empty()) {
            lines.push(cap.to_owned());
        }
        if lat != 0.0 || lon != 0.0 {
            lines.push(format!("https://maps.google.com/?q={lat},{lon}"));
        }
        return lines.join("\n");
    }
    if let Some(poll) = msg
        .poll_creation_message
        .as_option()
        .or(msg.poll_creation_message_v2.as_option())
        .or(msg.poll_creation_message_v3.as_option())
    {
        let question = poll
            .name
            .as_deref()
            .filter(|s| !s.is_empty())
            .unwrap_or("Enquete");
        let mut lines = vec![format!("📊 {question}")];
        for opt in &poll.options {
            if let Some(name) = opt.option_name.as_deref().filter(|s| !s.is_empty()) {
                lines.push(format!("• {name}"));
            }
        }
        return lines.join("\n");
    }
    if let Some(ev) = msg.event_message.as_option() {
        let name = ev
            .name
            .as_deref()
            .filter(|s| !s.is_empty())
            .unwrap_or("Evento");
        let mut lines = vec![format!("📅 {name}")];
        if let Some(desc) = ev.description.as_deref().filter(|s| !s.is_empty()) {
            lines.push(desc.to_owned());
        }
        return lines.join("\n");
    }
    if let Some(inv) = msg.group_invite_message.as_option() {
        let name = inv
            .group_name
            .as_deref()
            .filter(|s| !s.is_empty())
            .unwrap_or("Grupo");
        return format!("👥 Convite de grupo: {name}");
    }
    if let Some(inter) = msg.interactive_message.as_option() {
        let mut lines = Vec::new();
        if let Some(h) = inter.header.as_option()
            && let Some(t) = h.title.as_deref().filter(|s| !s.is_empty())
        {
            lines.push(t.to_owned());
        }
        if let Some(b) = inter.body.as_option()
            && let Some(t) = b.text.as_deref().filter(|s| !s.is_empty())
        {
            lines.push(t.to_owned());
        }
        if let Some(f) = inter.footer.as_option()
            && let Some(t) = f.text.as_deref().filter(|s| !s.is_empty())
        {
            lines.push(t.to_owned());
        }
        if !lines.is_empty() {
            return lines.join("\n");
        }
    }
    if let Some(btns) = msg.buttons_message.as_option() {
        let mut lines = Vec::new();
        if let Some(t) = btns.content_text.as_deref().filter(|s| !s.is_empty()) {
            lines.push(t.to_owned());
        }
        if let Some(f) = btns.footer_text.as_deref().filter(|s| !s.is_empty()) {
            lines.push(f.to_owned());
        }
        if !lines.is_empty() {
            return lines.join("\n");
        }
    }
    if let Some(list) = msg.list_message.as_option() {
        let mut lines = Vec::new();
        if let Some(t) = list.title.as_deref().filter(|s| !s.is_empty()) {
            lines.push(t.to_owned());
        }
        if let Some(d) = list.description.as_deref().filter(|s| !s.is_empty()) {
            lines.push(d.to_owned());
        }
        if !lines.is_empty() {
            return lines.join("\n");
        }
    }
    if msg.placeholder_message.is_set() {
        return "[Mensagem disponível apenas no celular]".to_owned();
    }
    if msg.call_log_messsage.is_set() || msg.scheduled_call_creation_message.is_set() {
        return "📞 Chamada".to_owned();
    }
    if msg.product_message.is_set() || msg.order_message.is_set() {
        return "🛍️ Produto / Pedido".to_owned();
    }
    if msg.send_payment_message.is_set()
        || msg.request_payment_message.is_set()
        || msg.payment_invite_message.is_set()
        || msg.invoice_message.is_set()
    {
        return "💳 Pagamento".to_owned();
    }
    String::new()
}

fn extract_reply_id(msg: &wa::Message) -> Option<String> {
    let ctx = msg
        .extended_text_message
        .as_option()
        .and_then(|m| m.context_info.as_option())
        .or_else(|| msg.image_message.as_option().and_then(|m| m.context_info.as_option()))
        .or_else(|| msg.video_message.as_option().and_then(|m| m.context_info.as_option()))
        .or_else(|| msg.document_message.as_option().and_then(|m| m.context_info.as_option()))
        .or_else(|| msg.audio_message.as_option().and_then(|m| m.context_info.as_option()));
    ctx.and_then(|c| c.stanza_id.clone()).filter(|s| !s.is_empty())
}

fn b64(bytes: Option<&[u8]>) -> Option<String> {
    bytes.map(|b| base64::engine::general_purpose::STANDARD.encode(b))
}

fn extract_media(msg: &wa::Message) -> Option<MediaInfo> {
    if let Some(img) = msg.image_message.as_option() {
        let mime = img.mimetype.clone().unwrap_or_else(|| "image/jpeg".to_owned());
        let ext = if mime.contains("png") {
            "png"
        } else if mime.contains("webp") {
            "webp"
        } else {
            "jpg"
        };
        let desc = DownloadDescriptor {
            kind: "image".to_owned(),
            direct_path: img.direct_path.clone(),
            url: img.url.clone(),
            media_key: b64(img.media_key.as_deref()),
            file_sha256: b64(img.file_sha256.as_deref()),
            file_enc_sha256: b64(img.file_enc_sha256.as_deref()),
            file_length: img.file_length,
            thumbnail: b64(img.jpeg_thumbnail.as_deref().filter(|b| !b.is_empty())),
            ptt: None,
            seconds: None,
            waveform: None,
        };
        return Some(MediaInfo {
            kind: "image".to_owned(),
            filename: format!("image.{ext}"),
            size: img.file_length.unwrap_or(0) as i64,
            mimetype: mime,
            media_json: serde_json::to_string(&desc).unwrap_or_default(),
        });
    }
    if let Some(doc) = msg.document_message.as_option() {
        let mime = doc
            .mimetype
            .clone()
            .unwrap_or_else(|| "application/octet-stream".to_owned());
        let filename = doc
            .file_name
            .clone()
            .or_else(|| doc.title.clone())
            .filter(|s| !s.is_empty())
            .unwrap_or_else(|| "document".to_owned());
        let desc = DownloadDescriptor {
            kind: "document".to_owned(),
            direct_path: doc.direct_path.clone(),
            url: doc.url.clone(),
            media_key: b64(doc.media_key.as_deref()),
            file_sha256: b64(doc.file_sha256.as_deref()),
            file_enc_sha256: b64(doc.file_enc_sha256.as_deref()),
            file_length: doc.file_length,
            thumbnail: b64(doc.jpeg_thumbnail.as_deref().filter(|b| !b.is_empty())),
            ptt: None,
            seconds: None,
            waveform: None,
        };
        return Some(MediaInfo {
            kind: "document".to_owned(),
            filename,
            size: doc.file_length.unwrap_or(0) as i64,
            mimetype: mime,
            media_json: serde_json::to_string(&desc).unwrap_or_default(),
        });
    }
    if let Some(vid) = msg
        .video_message
        .as_option()
        .or(msg.ptv_message.as_option())
    {
        let mime = vid.mimetype.clone().unwrap_or_else(|| "video/mp4".to_owned());
        let desc = DownloadDescriptor {
            kind: "video".to_owned(),
            direct_path: vid.direct_path.clone(),
            url: vid.url.clone(),
            media_key: b64(vid.media_key.as_deref()),
            file_sha256: b64(vid.file_sha256.as_deref()),
            file_enc_sha256: b64(vid.file_enc_sha256.as_deref()),
            file_length: vid.file_length,
            thumbnail: b64(vid.jpeg_thumbnail.as_deref().filter(|b| !b.is_empty())),
            ptt: None,
            seconds: None,
            waveform: None,
        };
        return Some(MediaInfo {
            kind: "video".to_owned(),
            filename: "video.mp4".to_owned(),
            size: vid.file_length.unwrap_or(0) as i64,
            mimetype: mime,
            media_json: serde_json::to_string(&desc).unwrap_or_default(),
        });
    }
    if let Some(stk) = msg.sticker_message.as_option() {
        let mime = stk.mimetype.clone().unwrap_or_else(|| "image/webp".to_owned());
        let desc = DownloadDescriptor {
            kind: "sticker".to_owned(),
            direct_path: stk.direct_path.clone(),
            url: stk.url.clone(),
            media_key: b64(stk.media_key.as_deref()),
            file_sha256: b64(stk.file_sha256.as_deref()),
            file_enc_sha256: b64(stk.file_enc_sha256.as_deref()),
            file_length: stk.file_length,
            thumbnail: None,
            ptt: None,
            seconds: None,
            waveform: None,
        };
        return Some(MediaInfo {
            kind: "sticker".to_owned(),
            filename: "sticker.webp".to_owned(),
            size: stk.file_length.unwrap_or(0) as i64,
            mimetype: mime,
            media_json: serde_json::to_string(&desc).unwrap_or_default(),
        });
    }
    if let Some(aud) = msg.audio_message.as_option() {
        let mime = aud.mimetype.clone().unwrap_or_else(|| "audio/ogg".to_owned());
        let desc = DownloadDescriptor {
            kind: "audio".to_owned(),
            direct_path: aud.direct_path.clone(),
            url: aud.url.clone(),
            media_key: b64(aud.media_key.as_deref()),
            file_sha256: b64(aud.file_sha256.as_deref()),
            file_enc_sha256: b64(aud.file_enc_sha256.as_deref()),
            file_length: aud.file_length,
            thumbnail: None,
            ptt: Some(aud.ptt.unwrap_or(false)),
            seconds: aud.seconds.filter(|&s| s > 0),
            waveform: aud.waveform.clone().filter(|w| !w.is_empty()),
        };
        return Some(MediaInfo {
            kind: "audio".to_owned(),
            filename: if aud.ptt.unwrap_or(false) {
                "voice.ogg".to_owned()
            } else {
                "audio.ogg".to_owned()
            },
            size: aud.file_length.unwrap_or(0) as i64,
            mimetype: mime,
            media_json: serde_json::to_string(&desc).unwrap_or_default(),
        });
    }
    None
}

async fn resolve_registered_jid(client: &Client, jid: &Jid) -> (Option<Jid>, Option<Jid>) {
    if !jid.is_pn() && !jid.is_lid() {
        return (None, None);
    }
    let mut candidates = vec![jid.to_non_ad()];
    // Brazilian mobile numbers in address books often carry the 9th digit
    // (55 + 2-digit DDD + 9 + 8 digits = 13 digits) while older WhatsApp
    // accounts are registered with 12 digits (without the 9), or vice versa.
    if jid.is_pn() {
        let user = jid.user_base();
        if user.starts_with("55") && user.bytes().all(|b| b.is_ascii_digit()) {
            if user.len() == 13 && user.as_bytes()[4] == b'9' {
                let without_nine = format!("{}{}", &user[..4], &user[5..]);
                candidates.push(Jid::pn(&without_nine));
            } else if user.len() == 12 {
                let with_nine = format!("{}9{}", &user[..4], &user[4..]);
                candidates.push(Jid::pn(&with_nine));
            }
        }
    }
    match client.contacts().is_on_whatsapp(&candidates).await {
        Ok(results) => {
            for r in &results {
                eprintln!(
                    "[omajim-wa] is_on_whatsapp: jid={} registered={} lid={:?}",
                    r.jid, r.is_registered, r.lid
                );
            }
            if let Some(found) = results.into_iter().find(|r| r.is_registered) {
                (Some(found.jid.to_non_ad()), found.lid.map(|l| l.to_non_ad()))
            } else {
                (None, None)
            }
        }
        Err(err) => {
            eprintln!("[omajim-wa] is_on_whatsapp failed: {err}");
            (None, None)
        }
    }
}

fn is_usable_name(s: &str) -> bool {
    let trimmed = s.trim();
    if trimmed.is_empty() {
        return false;
    }
    // Reject WhatsApp's masked phone placeholders like "+55········17" or bare phone numbers.
    if trimmed.starts_with('+') && !trimmed.chars().any(|c| c.is_alphabetic()) {
        return false;
    }
    !trimmed.contains('·') && !trimmed.contains('•') && !trimmed.contains('‧') && !trimmed.contains('∙')
}

fn normalize_unix_ts(raw: u64) -> i64 {
    if raw == 0 {
        0
    } else if raw > 10_000_000_000 {
        (raw / 1000) as i64
    } else {
        raw as i64
    }
}

fn chrono_unix_now() -> i64 {
    std::time::SystemTime::now()
        .duration_since(std::time::UNIX_EPOCH)
        .map(|d| d.as_secs() as i64)
        .unwrap_or(0)
}

#[unsafe(no_mangle)]
pub extern "C" fn omajim_wa_create(
    data_dir: *const c_char,
    device_name: *const c_char,
    callback: EventCallback,
    userdata: *mut c_void,
) -> *mut OmajimWaHandle {
    if data_dir.is_null() {
        return std::ptr::null_mut();
    }
    let data_dir = unsafe { CStr::from_ptr(data_dir) }
        .to_string_lossy()
        .into_owned();
    let device_name = if device_name.is_null() {
        String::new()
    } else {
        unsafe { CStr::from_ptr(device_name) }
            .to_string_lossy()
            .into_owned()
    };

    let (tx, mut rx) = mpsc::unbounded_channel::<WorkerInput>();
    let worker_tx = tx.clone();
    let sink = CallbackSink {
        cb: callback,
        userdata: userdata as usize,
        lock: Arc::new(Mutex::new(())),
    };

    let thread = std::thread::Builder::new()
        .name("omajim-wa".to_owned())
        .spawn(move || {
            let Ok(rt) = tokio::runtime::Builder::new_multi_thread()
                .worker_threads(2)
                .enable_all()
                .build()
            else {
                return;
            };
            rt.block_on(async move {
                let mut worker = Worker::new(PathBuf::from(data_dir), device_name, sink, worker_tx);
                while let Some(input) = rx.recv().await {
                    match input {
                        WorkerInput::Command(cmd) => worker.handle_command(cmd).await,
                        WorkerInput::WaEvent(ev) => worker.handle_wa_event(ev).await,
                        WorkerInput::Internal(ev) => worker.handle_internal(ev),
                        WorkerInput::Shutdown => {
                            worker.stop().await;
                            break;
                        }
                    }
                }
            });
        })
        .ok();

    let Some(thread) = thread else {
        return std::ptr::null_mut();
    };

    Box::into_raw(Box::new(OmajimWaHandle {
        cmd_tx: tx,
        thread: Some(thread),
    }))
}

#[unsafe(no_mangle)]
pub extern "C" fn omajim_wa_send_command(handle: *mut OmajimWaHandle, json_utf8: *const c_char) {
    if handle.is_null() || json_utf8.is_null() {
        return;
    }
    let handle = unsafe { &*handle };
    let Ok(text) = unsafe { CStr::from_ptr(json_utf8) }.to_str() else {
        return;
    };
    match serde_json::from_str::<Command>(text) {
        Ok(cmd) => {
            let _ = handle.cmd_tx.send(WorkerInput::Command(cmd));
        }
        Err(err) => {
            eprintln!("[omajim-wa] invalid command JSON: {err}");
        }
    }
}

#[unsafe(no_mangle)]
pub extern "C" fn omajim_wa_destroy(handle: *mut OmajimWaHandle) {
    if handle.is_null() {
        return;
    }
    let mut handle = unsafe { Box::from_raw(handle) };
    let _ = handle.cmd_tx.send(WorkerInput::Shutdown);
    if let Some(thread) = handle.thread.take() {
        let _ = thread.join();
    }
}
