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
        #[serde(default)]
        is_sticker: bool,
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
    // Archives or unarchives a conversation on every device.
    SetArchived {
        chat: String,
        archived: bool,
    },
    // Pins or unpins a conversation on every device.
    SetPinned {
        chat: String,
        pinned: bool,
    },
    // Deletes one of our messages for everyone in the chat.
    RevokeMessage {
        chat: String,
        message_id: String,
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
    VotePoll {
        chat: String,
        poll_id: String,
        creator: String,
        secret_b64: String,
        options: Vec<String>,
        selected_indices: Vec<usize>,
    },
    DecryptPollVote {
        chat: String,
        poll_id: String,
        creator: String,
        voter: String,
        secret_b64: String,
        options: Vec<String>,
        enc_payload_b64: String,
        enc_iv_b64: String,
        stamp: i64,
    },
    FetchHistory {
        chat: String,
        anchor_id: String,
        anchor_from_me: bool,
        anchor_timestamp: i64,
        count: i32,
        #[serde(default)]
        message_id: Option<String>,
        #[serde(default)]
        message_from_me: bool,
        #[serde(default)]
        message_sender: Option<String>,
    },
    RespondEvent {
        chat: String,
        event_id: String,
        creator: String,
        secret_b64: String,
        status: String,
    },
    DecryptEventResponse {
        chat: String,
        event_id: String,
        creator: String,
        responder: String,
        secret_b64: String,
        enc_payload_b64: String,
        enc_iv_b64: String,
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
    PollVoted {
        chat: String,
        poll_id: String,
        choices: Vec<usize>,
        ok: bool,
        error: Option<String>,
    },
    PollVoteDecrypted {
        chat: String,
        poll_id: String,
        voter: String,
        choices: Vec<usize>,
        stamp: i64,
    },
    EventResponded {
        chat: String,
        event_id: String,
        status: String,
        ok: bool,
        error: Option<String>,
    },
    EventResponseDecrypted {
        chat: String,
        event_id: String,
        responder: String,
        status: String,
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
        #[serde(skip_serializing_if = "Option::is_none")]
        card_json: Option<String>,
        #[serde(skip_serializing_if = "Option::is_none")]
        link: Option<LinkInfo>,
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
    MessageRevoked {
        chat: String,
        id: String,
    },
    Reaction {
        chat: String,
        message_id: String,
        sender: String,
        emoji: String,
        // Ours, from another device; and one that just came, not history.
        outgoing: bool,
        live: bool,
    },
    Receipt {
        chat: String,
        message_ids: Vec<String>,
        kind: String,
        #[serde(skip_serializing_if = "Option::is_none")]
        until: Option<i64>,
        // In a group, who read or got it: each participant sends their own.
        #[serde(skip_serializing_if = "Option::is_none")]
        reader: Option<String>,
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
    // Archiving or pinning from here didn't reach WhatsApp; action is
    // "archive" or "pin", value what was asked.
    ChatActionFailed {
        chat: String,
        action: String,
        value: bool,
        error: String,
    },
    ChatFlags {
        chat: String,
        #[serde(skip_serializing_if = "Option::is_none")]
        muted: Option<bool>,
        #[serde(skip_serializing_if = "Option::is_none")]
        archived: Option<bool>,
        // When it was pinned, in seconds; 0 once unpinned.
        #[serde(skip_serializing_if = "Option::is_none")]
        pinned: Option<i64>,
    },
    PollVoteRaw {
        chat: String,
        poll_id: String,
        voter: String,
        enc_payload_b64: String,
        enc_iv_b64: String,
        stamp: i64,
    },
    PollVoteDecrypted {
        chat: String,
        poll_id: String,
        voter: String,
        choices: Vec<usize>,
        stamp: i64,
    },
    PollVoted {
        chat: String,
        poll_id: String,
        voter: String,
        choices: Vec<usize>,
        ok: bool,
        #[serde(skip_serializing_if = "Option::is_none")]
        error: Option<String>,
    },
    EventResponseRaw {
        chat: String,
        event_id: String,
        responder: String,
        enc_payload_b64: String,
        enc_iv_b64: String,
    },
    EventResponseDecrypted {
        chat: String,
        event_id: String,
        responder: String,
        status: String,
    },
    EventResponded {
        chat: String,
        event_id: String,
        responder: String,
        status: String,
        ok: bool,
        #[serde(skip_serializing_if = "Option::is_none")]
        error: Option<String>,
    },
    EventCover {
        chat: String,
        event_id: String,
        #[serde(skip_serializing_if = "Option::is_none")]
        thumbnail_b64: Option<String>,
        #[serde(skip_serializing_if = "Option::is_none")]
        media_json: Option<String>,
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
    #[serde(skip_serializing_if = "Option::is_none")]
    archived: Option<bool>,
    // When it was pinned, in seconds; 0 when it isn't.
    #[serde(skip_serializing_if = "Option::is_none")]
    pinned: Option<i64>,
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
    #[serde(skip_serializing_if = "Option::is_none")]
    card_json: Option<String>,
    #[serde(skip_serializing_if = "Option::is_none")]
    link: Option<LinkInfo>,
    history: bool,
}

// The card the sender's phone made for the link in a text message.
#[derive(Debug, Clone, Serialize, Deserialize)]
struct LinkInfo {
    url: String,
    title: String,
    description: String,
    #[serde(skip_serializing_if = "Option::is_none")]
    thumbnail: Option<String>,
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
    #[serde(default, skip_serializing_if = "Option::is_none")]
    animated: Option<bool>,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    audio: Option<Box<DownloadDescriptor>>,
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
    // The address WhatsApp keys a conversation's app state by (its number
    // or its LID), as last seen in a mute, archive or pin, or in the
    // history sync, to archive and pin it from here under the same one.
    action_jids: HashMap<String, String>,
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
            action_jids: HashMap::new(),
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

    // Archives or pins (or undoes it) as the phone would, under the address
    // WhatsApp keys the conversation by; a failure goes back to Omajim.
    // On success the message turns into "deleted" here as it does when
    // another device deletes it; a failure says why.
    fn revoke_message(&self, chat: String, message_id: String) {
        let sink = self.sink.clone();
        let fail = move |chat: String, error: String| {
            sink.emit(&OutEvent::ChatActionFailed {
                chat,
                action: "revoke".to_owned(),
                value: true,
                error,
            });
        };
        let target = self.action_jids.get(&chat).cloned().unwrap_or_else(|| chat.clone());
        let Some(client) = self.client.clone() else {
            fail(chat, "Not connected".to_owned());
            return;
        };
        let Ok(jid) = Jid::from_str(&target) else {
            fail(chat, format!("Invalid address: {target}"));
            return;
        };
        let sink = self.sink.clone();
        tokio::spawn(async move {
            match client
                .revoke_message_raw(jid, message_id.clone(), whatsapp_rust::RevokeType::Sender)
                .await
            {
                Ok(_) => sink.emit(&OutEvent::MessageRevoked { chat, id: message_id }),
                Err(error) => fail(chat, error.to_string()),
            }
        });
    }

    fn send_chat_action(&self, chat: String, action: &'static str, value: bool) {
        let sink = self.sink.clone();
        let fail = move |chat: String, error: String| {
            sink.emit(&OutEvent::ChatActionFailed {
                chat,
                action: action.to_owned(),
                value,
                error,
            });
        };
        let target = self.action_jids.get(&chat).cloned().unwrap_or_else(|| chat.clone());
        let Some(client) = self.client.clone() else {
            fail(chat, "Not connected".to_owned());
            return;
        };
        let Ok(jid) = Jid::from_str(&target) else {
            fail(chat, format!("Invalid address: {target}"));
            return;
        };
        tokio::spawn(async move {
            let actions = client.chat_actions();
            let result = match (action, value) {
                ("archive", true) => actions.archive_chat(&jid, None).await,
                ("archive", false) => actions.unarchive_chat(&jid, None).await,
                (_, true) => actions.pin_chat(&jid).await,
                (_, false) => actions.unpin_chat(&jid).await,
            };
            if let Err(error) = result {
                fail(chat, error.to_string());
            }
        });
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
            Command::RevokeMessage { chat, message_id } => {
                self.revoke_message(chat, message_id);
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
                is_sticker,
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

                        let mut msg = if is_sticker {
                            let animated = is_animated_webp(&bytes);
                            let upload = client
                                .upload(bytes, MediaType::Sticker, UploadOptions::default())
                                .await?;
                            let mut sticker = wa::message::StickerMessage::default();
                            sticker.url = Some(upload.url);
                            sticker.direct_path = Some(upload.direct_path);
                            sticker.media_key = Some(upload.media_key.to_vec());
                            sticker.file_enc_sha256 = Some(upload.file_enc_sha256.to_vec());
                            sticker.file_sha256 = Some(upload.file_sha256.to_vec());
                            sticker.file_length = Some(upload.file_length);
                            sticker.mimetype = Some("image/webp".to_owned());
                            sticker.is_animated = Some(animated);
                            let mut proto = wa::Message::default();
                            proto.sticker_message = Some(sticker).into();
                            proto
                        } else if is_image || mime.starts_with("image/") {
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
            Command::SetArchived { chat, archived } => {
                self.send_chat_action(chat, "archive", archived);
            }
            Command::SetPinned { chat, pinned } => {
                self.send_chat_action(chat, "pin", pinned);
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
            Command::VotePoll {
                chat,
                poll_id,
                creator,
                secret_b64,
                options,
                selected_indices,
            } => {
                let Some(client) = self.client.clone() else {
                    self.sink.emit(&OutEvent::PollVoted {
                        chat,
                        poll_id,
                        voter: self.me_pn.clone().or_else(|| self.me_lid.clone()).unwrap_or_default(),
                        choices: selected_indices,
                        ok: false,
                        error: Some("Not connected to WhatsApp".to_owned()),
                    });
                    return;
                };
                let canonical_chat = self.canonical_str(&chat);
                let target_str = self
                    .chat_to_target
                    .get(&canonical_chat)
                    .cloned()
                    .unwrap_or_else(|| canonical_chat.clone());
                let Ok(chat_jid) = Jid::from_str(&target_str) else {
                    self.sink.emit(&OutEvent::PollVoted {
                        chat,
                        poll_id,
                        voter: self.me_pn.clone().or_else(|| self.me_lid.clone()).unwrap_or_default(),
                        choices: selected_indices,
                        ok: false,
                        error: Some("Invalid chat JID".to_owned()),
                    });
                    return;
                };
                let Ok(creator_jid) = Jid::from_str(&creator) else {
                    self.sink.emit(&OutEvent::PollVoted {
                        chat,
                        poll_id,
                        voter: self.me_pn.clone().or_else(|| self.me_lid.clone()).unwrap_or_default(),
                        choices: selected_indices,
                        ok: false,
                        error: Some("Invalid poll creator".to_owned()),
                    });
                    return;
                };
                let Ok(secret) = base64::engine::general_purpose::STANDARD.decode(&secret_b64) else {
                    self.sink.emit(&OutEvent::PollVoted {
                        chat,
                        poll_id,
                        voter: self.me_pn.clone().or_else(|| self.me_lid.clone()).unwrap_or_default(),
                        choices: selected_indices,
                        ok: false,
                        error: Some("Missing poll encryption key".to_owned()),
                    });
                    return;
                };
                let names: Vec<String> = selected_indices
                    .iter()
                    .filter_map(|&idx| options.get(idx).cloned())
                    .collect();
                let tx = self.tx.clone();
                tokio::spawn(async move {
                    let res = client
                        .polls()
                        .vote_raw(chat_jid, &poll_id, &creator_jid, &secret, &names)
                        .await;
                    if let Err(ref err) = res {
                        eprintln!(
                            "[omajim-wa] vote_poll failed chat={chat} poll={poll_id} creator={creator_jid}: {err}"
                        );
                    }
                    let _ = tx.send(WorkerInput::Internal(InternalEvent::PollVoted {
                        chat,
                        poll_id,
                        choices: selected_indices,
                        ok: res.is_ok(),
                        error: res.err().map(|e| e.to_string()),
                    }));
                });
            }
            Command::DecryptPollVote {
                chat,
                poll_id,
                creator,
                voter,
                secret_b64,
                options,
                enc_payload_b64,
                enc_iv_b64,
                stamp,
            } => {
                let (Some(client), Ok(creator_jid), Ok(voter_jid)) = (
                    self.client.clone(),
                    Jid::from_str(&creator),
                    Jid::from_str(&voter),
                ) else {
                    return;
                };
                let (Ok(secret), Ok(enc_payload), Ok(enc_iv)) = (
                    base64::engine::general_purpose::STANDARD.decode(&secret_b64),
                    base64::engine::general_purpose::STANDARD.decode(&enc_payload_b64),
                    base64::engine::general_purpose::STANDARD.decode(&enc_iv_b64),
                ) else {
                    return;
                };
                let tx = self.tx.clone();
                tokio::spawn(async move {
                    let ciphertext = whatsapp_rust::features::PollVoteCiphertext {
                        enc_payload: &enc_payload,
                        enc_iv: &enc_iv,
                    };
                    if let Ok(hashes) = client
                        .polls()
                        .decrypt_vote_raw(ciphertext, &secret, &poll_id, &creator_jid, &voter_jid)
                        .await
                        && let Some(choices) = poll_choices_from_hashes(&options, &hashes)
                    {
                        let _ = tx.send(WorkerInput::Internal(InternalEvent::PollVoteDecrypted {
                            chat,
                            poll_id,
                            voter,
                            choices,
                            stamp,
                        }));
                    }
                });
            }
            Command::FetchHistory {
                chat,
                anchor_id,
                anchor_from_me,
                anchor_timestamp,
                count,
                message_id,
                message_from_me,
                message_sender,
            } => {
                let Some(client) = self.client.clone() else {
                    return;
                };
                let canonical_chat = self.canonical_str(&chat);
                let target_str = self
                    .chat_to_target
                    .get(&canonical_chat)
                    .cloned()
                    .unwrap_or_else(|| canonical_chat.clone());
                let Ok(jid) = Jid::from_str(&target_str) else {
                    return;
                };
                let lid_jid = if jid.is_pn() {
                    self.pn_to_lid
                        .get(jid.user_base())
                        .and_then(|l| Jid::from_str(&format!("{l}@lid")).ok())
                } else {
                    None
                };
                let me_jid = self
                    .me_pn
                    .as_deref()
                    .or(self.me_lid.as_deref())
                    .and_then(|s| Jid::from_str(s).ok());
                let count = count.clamp(1, 50);
                tokio::spawn(async move {
                    // 1. Ask the primary phone to resend the exact message via PDO
                    // PLACEHOLDER_MESSAGE_RESEND (automatically resolves PN -> LID
                    // and returns the full protobuf including poll message_secret).
                    if let Some(ref mid) = message_id
                        && !mid.is_empty()
                    {
                        let sender_jid = if message_from_me {
                            me_jid.clone()
                        } else if jid.is_group() {
                            message_sender
                                .as_deref()
                                .and_then(|s| Jid::from_str(s).ok())
                        } else {
                            Some(jid.clone())
                        };
                        if let Some(sender) = sender_jid {
                            let mut info = MessageInfo::default();
                            info.id = mid.as_str().into();
                            info.source.chat = jid.clone();
                            info.source.sender = sender;
                            info.source.is_from_me = message_from_me;
                            info.source.is_group = jid.is_group();
                            match client
                                .retry_pdo_placeholder_resend_request(&Arc::new(info))
                                .await
                            {
                                Ok(req) => {
                                    eprintln!(
                                        "[omajim-wa] placeholder_resend chat={jid} mid={mid} req={req:?}"
                                    );
                                }
                                Err(err) => {
                                    eprintln!(
                                        "[omajim-wa] placeholder_resend failed chat={jid} mid={mid}: {err}"
                                    );
                                }
                            }
                        }
                    }

                    // 2. Request on-demand history from the phone using the chat's
                    // LID if migrated (else PN/group JID) to also recover poll votes.
                    let history_jid = if let Some(lid) = lid_jid {
                        lid
                    } else if jid.is_pn() {
                        client
                            .get_lid_pn_entry(&jid)
                            .await
                            .ok()
                            .flatten()
                            .and_then(|e| Jid::from_str(&format!("{}@lid", e.lid)).ok())
                            .unwrap_or_else(|| jid.clone())
                    } else {
                        jid.clone()
                    };
                    eprintln!(
                        "[omajim-wa] fetch_message_history chat={chat} target={history_jid} anchor={anchor_id} from_me={anchor_from_me} ts={anchor_timestamp} count={count}"
                    );
                    match client
                        .fetch_message_history(
                            &history_jid,
                            &anchor_id,
                            anchor_from_me,
                            anchor_timestamp,
                            count,
                        )
                        .await
                    {
                        Ok(req_id) => {
                            eprintln!("[omajim-wa] fetch_message_history sent req_id={req_id}");
                        }
                        Err(err) => {
                            eprintln!("[omajim-wa] fetch_message_history failed chat={chat}: {err}");
                        }
                    }
                });
            }
            Command::RespondEvent {
                chat,
                event_id,
                creator,
                secret_b64,
                status,
            } => {
                let Some(client) = self.client.clone() else {
                    self.sink.emit(&OutEvent::EventResponded {
                        chat,
                        event_id,
                        responder: self.me_pn.clone().or_else(|| self.me_lid.clone()).unwrap_or_default(),
                        status,
                        ok: false,
                        error: Some("Not connected to WhatsApp".to_owned()),
                    });
                    return;
                };
                let canonical_chat = self.canonical_str(&chat);
                let target_str = self
                    .chat_to_target
                    .get(&canonical_chat)
                    .cloned()
                    .unwrap_or_else(|| canonical_chat.clone());
                let (Ok(chat_jid), Ok(creator_jid), Ok(secret)) = (
                    Jid::from_str(&target_str),
                    Jid::from_str(&creator),
                    base64::engine::general_purpose::STANDARD.decode(&secret_b64),
                ) else {
                    self.sink.emit(&OutEvent::EventResponded {
                        chat,
                        event_id,
                        responder: self.me_pn.clone().or_else(|| self.me_lid.clone()).unwrap_or_default(),
                        status,
                        ok: false,
                        error: Some("Missing event encryption key".to_owned()),
                    });
                    return;
                };
                let mut chat_jid = chat_jid;
                if chat_jid.is_pn()
                    && let Some(l) = self.pn_to_lid.get(chat_jid.user_base())
                    && let Ok(lid) = Jid::from_str(&format!("{l}@lid"))
                {
                    chat_jid = lid;
                }
                let mut creator_jid = creator_jid;
                if chat_jid.is_lid() && creator_jid.is_pn() {
                    if let Some(l) = self.pn_to_lid.get(creator_jid.user_base())
                        && let Ok(lid) = Jid::from_str(&format!("{l}@lid"))
                    {
                        creator_jid = lid;
                    }
                }
                let resp_type = match status.as_str() {
                    "going" => wa::message::event_response_message::EventResponseType::GOING,
                    "not_going" => wa::message::event_response_message::EventResponseType::NOT_GOING,
                    "maybe" => wa::message::event_response_message::EventResponseType::MAYBE,
                    _ => wa::message::event_response_message::EventResponseType::UNKNOWN,
                };
                let tx = self.tx.clone();
                tokio::spawn(async move {
                    let result: anyhow::Result<()> = async {
                        if chat_jid.is_pn()
                            && let Ok(Some(entry)) = client.get_lid_pn_entry(&chat_jid).await
                            && !entry.lid.is_empty()
                            && let Ok(lid) = Jid::from_str(&format!("{}@lid", entry.lid))
                        {
                            chat_jid = lid;
                        }
                        if chat_jid.is_lid() && creator_jid.is_pn()
                            && let Ok(Some(entry)) = client.get_lid_pn_entry(&creator_jid).await
                            && !entry.lid.is_empty()
                            && let Ok(lid) = Jid::from_str(&format!("{}@lid", entry.lid))
                        {
                            creator_jid = lid;
                        }
                        let own_pn = client
                            .pn()
                            .ok_or_else(|| anyhow::anyhow!("Not logged in"))?
                            .to_non_ad();
                        let responder_jid = if creator_jid.is_lid() || chat_jid.is_lid() {
                            client.lid().map(|l| l.to_non_ad()).unwrap_or_else(|| own_pn.clone())
                        } else {
                            own_pn.clone()
                        };
                        let creator_str = creator_jid.to_non_ad().to_string();
                        let responder_str = responder_jid.to_string();
                        let now_ms = std::time::SystemTime::now()
                            .duration_since(std::time::UNIX_EPOCH)
                            .map(|d| d.as_millis() as i64)
                            .unwrap_or(0);
                        let mut ev_resp = wa::message::EventResponseMessage::default();
                        ev_resp.response = Some(resp_type);
                        ev_resp.timestamp_ms = Some(now_ms);
                        let plaintext =
                            whatsapp_rust::waproto::codec::event_response_message_to_vec(&ev_resp);
                        let ctx = whatsapp_rust::wacore::secret_enc_addon::AddonContext {
                            stanza_id: &event_id,
                            parent_msg_original_sender: &creator_str,
                            modification_sender: &responder_str,
                            modification_type:
                                whatsapp_rust::wacore::secret_enc_addon::ModificationType::EventResponse,
                        };
                        let (enc_payload, iv) =
                            whatsapp_rust::wacore::secret_enc_addon::encrypt_addon(
                                &plaintext, &secret, &ctx,
                            )?;
                        let from_me = own_pn.is_same_user_as(&creator_jid)
                            || client
                                .lid()
                                .is_some_and(|l| l.is_same_user_as(&creator_jid));
                        let mut key = wa::MessageKey::default();
                        key.remote_jid = Some(chat_jid.to_string());
                        key.from_me = Some(from_me);
                        key.id = Some(event_id.clone());
                        if chat_jid.is_group() {
                            key.participant = Some(creator_str.clone());
                        }
                        let mut enc = wa::message::EncEventResponseMessage::default();
                        enc.event_creation_message_key = Some(key).into();
                        enc.enc_payload = Some(enc_payload);
                        enc.enc_iv = Some(iv.to_vec());
                        let mut proto = wa::Message::default();
                        proto.enc_event_response_message = Some(enc).into();
                        eprintln!(
                            "[omajim-wa] respond_event sending chat={chat_jid} event_id={event_id} creator={creator_str} responder={responder_str} from_me={from_me} status={status}"
                        );
                        client.send_message(chat_jid, proto).await?;
                        Ok(())
                    }
                    .await;
                    if let Err(ref e) = result {
                        eprintln!("[omajim-wa] respond_event failed event_id={event_id}: {e}");
                    }
                    let _ = tx.send(WorkerInput::Internal(InternalEvent::EventResponded {
                        chat,
                        event_id,
                        status,
                        ok: result.is_ok(),
                        error: result.err().map(|e| e.to_string()),
                    }));
                });
            }
            Command::DecryptEventResponse {
                chat,
                event_id,
                creator,
                responder,
                secret_b64,
                enc_payload_b64,
                enc_iv_b64,
            } => {
                let (Some(client), Ok(creator_jid), Ok(responder_jid)) = (
                    self.client.clone(),
                    Jid::from_str(&creator),
                    Jid::from_str(&responder),
                ) else {
                    return;
                };
                let (Ok(secret), Ok(enc_payload), Ok(enc_iv)) = (
                    base64::engine::general_purpose::STANDARD.decode(&secret_b64),
                    base64::engine::general_purpose::STANDARD.decode(&enc_payload_b64),
                    base64::engine::general_purpose::STANDARD.decode(&enc_iv_b64),
                ) else {
                    return;
                };
                let mut creator_alts = vec![creator_jid.to_non_ad().to_string()];
                if creator_jid.is_pn()
                    && let Some(l) = self.pn_to_lid.get(creator_jid.user_base())
                {
                    creator_alts.push(format!("{l}@lid"));
                } else if creator_jid.is_lid()
                    && let Some(p) = self.lid_to_pn.get(creator_jid.user_base())
                {
                    creator_alts.push(format!("{p}@s.whatsapp.net"));
                }
                let mut responder_alts = vec![responder_jid.to_non_ad().to_string()];
                if responder_jid.is_pn()
                    && let Some(l) = self.pn_to_lid.get(responder_jid.user_base())
                {
                    responder_alts.push(format!("{l}@lid"));
                } else if responder_jid.is_lid()
                    && let Some(p) = self.lid_to_pn.get(responder_jid.user_base())
                {
                    responder_alts.push(format!("{p}@s.whatsapp.net"));
                }
                let tx = self.tx.clone();
                tokio::spawn(async move {
                    if let Ok(Some(entry)) = client.get_lid_pn_entry(&creator_jid).await {
                        let a = format!("{}@lid", entry.lid);
                        let b = format!("{}@s.whatsapp.net", entry.phone_number);
                        if !creator_alts.contains(&a) { creator_alts.push(a); }
                        if !creator_alts.contains(&b) { creator_alts.push(b); }
                    }
                    if let Ok(Some(entry)) = client.get_lid_pn_entry(&responder_jid).await {
                        let a = format!("{}@lid", entry.lid);
                        let b = format!("{}@s.whatsapp.net", entry.phone_number);
                        if !responder_alts.contains(&a) { responder_alts.push(a); }
                        if !responder_alts.contains(&b) { responder_alts.push(b); }
                    }
                    for c in &creator_alts {
                        for r in &responder_alts {
                            let ctx = whatsapp_rust::wacore::secret_enc_addon::AddonContext {
                                stanza_id: &event_id,
                                parent_msg_original_sender: c,
                                modification_sender: r,
                                modification_type:
                                    whatsapp_rust::wacore::secret_enc_addon::ModificationType::EventResponse,
                            };
                            if let Ok(plain) = whatsapp_rust::wacore::secret_enc_addon::decrypt_addon(
                                &enc_payload,
                                &enc_iv,
                                &secret,
                                &ctx,
                            ) && let Ok(ev_resp) =
                                whatsapp_rust::waproto::codec::event_response_message_decode(&plain)
                            {
                                let status = event_response_status(ev_resp.response);
                                eprintln!(
                                    "[omajim-wa] decrypt_event_response ok event_id={event_id} responder={responder} status={status}"
                                );
                                let _ = tx.send(WorkerInput::Internal(
                                    InternalEvent::EventResponseDecrypted {
                                        chat,
                                        event_id,
                                        responder,
                                        status: status.to_owned(),
                                    },
                                ));
                                return;
                            }
                        }
                    }
                    eprintln!(
                        "[omajim-wa] decrypt_event_response failed event_id={event_id} creators={creator_alts:?} responders={responder_alts:?}"
                    );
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
            InternalEvent::PollVoted {
                chat,
                poll_id,
                choices,
                ok,
                error,
            } => {
                self.sink.emit(&OutEvent::PollVoted {
                    chat,
                    poll_id,
                    voter: self
                        .me_pn
                        .clone()
                        .or_else(|| self.me_lid.clone())
                        .unwrap_or_default(),
                    choices,
                    ok,
                    error,
                });
            }
            InternalEvent::PollVoteDecrypted {
                chat,
                poll_id,
                voter,
                choices,
                stamp,
            } => {
                let canonical_voter = self.canonical_str(&voter);
                self.sink.emit(&OutEvent::PollVoteDecrypted {
                    chat,
                    poll_id,
                    voter: canonical_voter,
                    choices,
                    stamp,
                });
            }
            InternalEvent::EventResponded {
                chat,
                event_id,
                status,
                ok,
                error,
            } => {
                self.sink.emit(&OutEvent::EventResponded {
                    chat,
                    event_id,
                    responder: self
                        .me_pn
                        .clone()
                        .or_else(|| self.me_lid.clone())
                        .unwrap_or_default(),
                    status,
                    ok,
                    error,
                });
            }
            InternalEvent::EventResponseDecrypted {
                chat,
                event_id,
                responder,
                status,
            } => {
                let canonical_responder = self.canonical_str(&responder);
                self.sink.emit(&OutEvent::EventResponseDecrypted {
                    chat,
                    event_id,
                    responder: canonical_responder,
                    status,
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
            E::UndecryptableMessage(u) => {
                self.ingest_undecryptable(&u.info, u.unavailable_type, u.decrypt_fail_mode);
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
                // The library leaves `is_group` unset on receipts; the chat's
                // address says it.
                let reader = (receipt.source.chat.is_group() && !receipt.source.is_from_me)
                    .then(|| self.canonical(&receipt.source.sender));
                if let Some(kind) = kind {
                    self.sink.emit(&OutEvent::Receipt {
                        chat,
                        message_ids: receipt.message_ids.iter().map(|id| id.to_string()).collect(),
                        kind: kind.to_owned(),
                        until: None,
                        reader,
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
                        reader: None,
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
                self.action_jids
                    .insert(chat.clone(), update.jid.to_non_ad().to_string());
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
                    pinned: None,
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
                self.action_jids
                    .insert(chat.clone(), update.jid.to_non_ad().to_string());
                self.sink.emit(&OutEvent::ChatFlags {
                    chat,
                    muted: None,
                    archived: Some(update.action.archived.unwrap_or(false)),
                    pinned: None,
                });
            }
            E::PinUpdate(update) => {
                if update.jid.is_lid()
                    && !self.lid_to_pn.contains_key(update.jid.user_base())
                    && let Some(client) = self.client.clone()
                    && let Ok(Some(entry)) = client.get_lid_pn_entry(&update.jid).await
                {
                    self.learn_lid_user(&entry.lid, &entry.phone_number);
                }
                let chat = self.canonical(&update.jid);
                self.action_jids
                    .insert(chat.clone(), update.jid.to_non_ad().to_string());
                if chat.ends_with("@newsletter") {
                    return;
                }
                // The pins go in the order they were made, newest on top.
                let pinned = if update.action.pinned.unwrap_or(false) {
                    update
                        .action_timestamp
                        .unwrap_or(update.timestamp)
                        .timestamp()
                        .max(1)
                } else {
                    0
                };
                self.sink.emit(&OutEvent::ChatFlags {
                    chat,
                    muted: None,
                    archived: None,
                    pinned: Some(pinned),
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

        let raw_sender = info.source.sender.to_non_ad().to_string();
        self.emit_parsed_message(
            &info.id,
            &chat,
            &sender,
            &raw_sender,
            &info.push_name,
            outgoing,
            stamp,
            is_group,
            message,
            already_read,
        );
    }

    fn ingest_undecryptable(
        &mut self,
        info: &MessageInfo,
        unavailable: wa_events::UnavailableType,
        mode: wa_events::DecryptFailMode,
    ) {
        self.learn_source(&info.source);
        if info.source.chat.is_status_broadcast()
            || info.source.chat.server == "newsletter"
            || mode == wa_events::DecryptFailMode::Hide
        {
            return;
        }
        let chat = self.canonical(&info.source.chat);
        let sender = self.canonical(&info.source.sender);
        let outgoing = info.source.is_from_me || self.is_me(&sender);
        if !outgoing && is_usable_name(&info.push_name) {
            self.push_names
                .insert(sender.clone(), info.push_name.to_string());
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

        let live_location = info.media_type
            == Some(whatsapp_rust::wacore::types::wire_enums::EncMediaType::LiveLocation);
        let (card_json, body) = if live_location {
            (
                Some("{\"type\":\"live_location_phone\"}".to_owned()),
                "[Mensagem disponível apenas no celular]".to_owned(),
            )
        } else {
            match unavailable {
                wa_events::UnavailableType::ViewOnce => (
                    Some("{\"type\":\"view_once\",\"media\":\"media\"}".to_owned()),
                    view_once_text("media").to_owned(),
                ),
                wa_events::UnavailableType::Hosted | wa_events::UnavailableType::Bot => (
                    Some("{\"type\":\"phone_only\"}".to_owned()),
                    "Esta mensagem só pode ser vista no celular.".to_owned(),
                ),
                _ => (
                    Some("{\"type\":\"waiting\"}".to_owned()),
                    "Aguardando esta mensagem. Abra o WhatsApp no seu celular.".to_owned(),
                ),
            }
        };

        self.sink.emit(&OutEvent::Message {
            id: info.id.to_string(),
            chat,
            sender,
            sender_name: info.push_name.to_string(),
            outgoing,
            body,
            stamp,
            is_group,
            reply_id: None,
            media: None,
            card_json,
            link: None,
            history: already_read,
        });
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
            {
                continue;
            }
            let chat = self.canonical_str(raw_id);
            self.action_jids
                .entry(chat.clone())
                .or_insert_with(|| raw_id.to_owned());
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
                        if raw_id.ends_with("@lid") {
                            self.me_lid
                                .as_deref()
                                .or(self.me_pn.as_deref())
                                .unwrap_or("")
                        } else {
                            self.me_pn
                                .as_deref()
                                .or(self.me_lid.as_deref())
                                .unwrap_or("")
                        }
                    } else {
                        raw_id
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
                if web.message_stub_type == Some(wa::web_message_info::StubType::REVOKE) {
                    self.sink.emit(&OutEvent::MessageRevoked {
                        chat: chat.clone(),
                        id: id.to_owned(),
                    });
                    if stamp > last_msg_ts {
                        last_msg_ts = stamp;
                    }
                    conv_messages.push(BatchMessage {
                        id: id.to_owned(),
                        chat: chat.clone(),
                        sender,
                        sender_name: sender_name.to_owned(),
                        outgoing,
                        body: "Esta mensagem foi apagada".to_owned(),
                        stamp,
                        is_group,
                        reply_id: None,
                        media: None,
                        card_json: Some("{\"type\":\"revoked\"}".to_owned()),
                        link: None,
                        history: true,
                    });
                    continue;
                }
                if let Some(raw_msg) = web.message.as_option() {
                    let base_msg = raw_msg.get_base_message();
                    if is_paired_media_child(base_msg) {
                        continue;
                    }
                    if let Some((event_id, thumbnail_b64, media_json)) = extract_event_cover(raw_msg, base_msg) {
                        self.sink.emit(&OutEvent::EventCover {
                            chat: chat.clone(),
                            event_id,
                            thumbnail_b64,
                            media_json,
                        });
                        continue;
                    }
                    let message = unwrap_message(raw_msg);
                    if message.reaction_message.is_set()
                        || message.protocol_message.is_set()
                        || message.poll_update_message.is_set()
                        || message.enc_event_response_message.is_set()
                    {
                        self.emit_parsed_message(
                            id, &chat, &sender, sender_raw, sender_name, outgoing, stamp, is_group, raw_msg, true,
                        );
                        continue;
                    }
                    let reply_id = extract_reply_id(message);
                    let view_once_kind = detect_view_once_media(raw_msg, message);
                    let media = if view_once_kind.is_some() {
                        None
                    } else {
                        extract_media(message)
                    };
                    let creator_jid = Jid::from_str(sender_raw)
                        .map(|j| j.to_non_ad().to_string())
                        .unwrap_or_else(|_| {
                            if outgoing {
                                self.me_pn
                                    .as_deref()
                                    .or(self.me_lid.as_deref())
                                    .unwrap_or(sender.as_str())
                                    .to_owned()
                            } else if is_group {
                                sender.clone()
                            } else {
                                chat.clone()
                            }
                        });
                    let mut card_json = if let Some(vo) = view_once_kind {
                        Some(serde_json::json!({"type": "view_once", "media": vo}).to_string())
                    } else {
                        extract_card(
                            raw_msg,
                            message,
                            &creator_jid,
                            stamp,
                            web.message_secret.as_deref(),
                            &web.poll_updates,
                            &web.event_responses,
                            |s| self.canonical_str(s),
                            self.me_pn.as_deref().or(self.me_lid.as_deref()).unwrap_or(""),
                            &chat,
                            is_group,
                        )
                    };
                    let mut body = if let Some(vo) = view_once_kind {
                        view_once_text(vo).to_owned()
                    } else {
                        extract_text(message)
                    };
                    if body.is_empty() && card_json.as_deref().is_some_and(|c| c.contains("\"type\":\"pix\"")) {
                        body = "💳 Pix".to_owned();
                    }
                    if body.is_empty() && media.is_none() && card_json.is_none() {
                        if is_unsupported_visible_message(message) {
                            card_json = Some("{\"type\":\"unsupported\"}".to_owned());
                            body = "Mensagem não suportada. Abra o WhatsApp no seu celular para vê-la.".to_owned();
                        } else {
                            continue;
                        }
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
                        card_json,
                        link: extract_link(message),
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
                archived: conv.archived,
                pinned: conv.pinned.map(i64::from),
            });
            batch_messages.extend(conv_messages);
        }

        if !batch_contacts.is_empty() || !batch_chats.is_empty() || !batch_messages.is_empty() {
            eprintln!(
                "[omajim-wa] history_sync sync_type={:?} convs={} chats={} msgs={}",
                sync.sync_type,
                conversations.len(),
                batch_chats.len(),
                batch_messages.len()
            );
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
        raw_sender: &str,
        sender_name: &str,
        outgoing: bool,
        stamp: i64,
        is_group: bool,
        raw_message: &wa::Message,
        history: bool,
    ) {
        let base_msg = raw_message.get_base_message();
        if is_paired_media_child(base_msg) {
            return;
        }
        if let Some((event_id, thumbnail_b64, media_json)) = extract_event_cover(raw_message, base_msg) {
            self.sink.emit(&OutEvent::EventCover {
                chat: chat.to_owned(),
                event_id,
                thumbnail_b64,
                media_json,
            });
            return;
        }
        let message = unwrap_message(raw_message);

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
                    outgoing,
                    live: !history,
                });
            }
            return;
        }

        // Protocol message (revoke / delete for everyone, or edited message)
        if let Some(proto) = message.protocol_message.as_option() {
            if proto.r#type == Some(wa::message::protocol_message::Type::REVOKE) {
                if let Some(key) = proto.key.as_option()
                    && let Some(target_id) = key.id.as_deref().filter(|s| !s.is_empty())
                {
                    self.sink.emit(&OutEvent::MessageRevoked {
                        chat: chat.to_owned(),
                        id: target_id.to_owned(),
                    });
                }
                return;
            }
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

        // Poll vote update (encrypted)
        if let Some(pu) = message.poll_update_message.as_option() {
            if let Some(key) = pu.poll_creation_message_key.as_option()
                && let Some(poll_id) = key.id.as_deref().filter(|s| !s.is_empty())
                && let Some(vote) = pu.vote.as_option()
                && let (Some(enc_payload), Some(enc_iv)) = (
                    b64(vote.enc_payload.as_deref().filter(|b| !b.is_empty())),
                    b64(vote.enc_iv.as_deref().filter(|b| !b.is_empty())),
                )
            {
                let voter = if outgoing {
                    self.me_pn
                        .as_deref()
                        .or(self.me_lid.as_deref())
                        .unwrap_or(sender)
                        .to_owned()
                } else {
                    sender.to_owned()
                };
                self.sink.emit(&OutEvent::PollVoteRaw {
                    chat: chat.to_owned(),
                    poll_id: poll_id.to_owned(),
                    voter,
                    enc_payload_b64: enc_payload,
                    enc_iv_b64: enc_iv,
                    stamp: pu
                        .sender_timestamp_ms
                        .map(|ms| normalize_unix_ts(ms.max(0) as u64))
                        .unwrap_or(stamp),
                });
            }
            return;
        }

        // Event RSVP response (encrypted)
        if let Some(er) = message.enc_event_response_message.as_option() {
            if let Some(key) = er.event_creation_message_key.as_option()
                && let Some(event_id) = key.id.as_deref().filter(|s| !s.is_empty())
                && let (Some(enc_payload), Some(enc_iv)) = (
                    b64(er.enc_payload.as_deref().filter(|b| !b.is_empty())),
                    b64(er.enc_iv.as_deref().filter(|b| !b.is_empty())),
                )
            {
                let responder = if outgoing {
                    self.me_pn
                        .as_deref()
                        .or(self.me_lid.as_deref())
                        .unwrap_or(sender)
                        .to_owned()
                } else if !raw_sender.is_empty() {
                    raw_sender.to_owned()
                } else {
                    sender.to_owned()
                };
                eprintln!(
                    "[omajim-wa] event_response_raw chat={chat} event_id={event_id} responder={responder} outgoing={outgoing}"
                );
                self.sink.emit(&OutEvent::EventResponseRaw {
                    chat: chat.to_owned(),
                    event_id: event_id.to_owned(),
                    responder,
                    enc_payload_b64: enc_payload,
                    enc_iv_b64: enc_iv,
                });
            }
            return;
        }

        let reply_id = extract_reply_id(message);
        let view_once_kind = detect_view_once_media(raw_message, message);
        let media = if view_once_kind.is_some() {
            None
        } else {
            extract_media(message)
        };
        let creator_jid = if !raw_sender.is_empty() {
            raw_sender
        } else if outgoing {
            self.me_pn
                .as_deref()
                .or(self.me_lid.as_deref())
                .unwrap_or(sender)
        } else if is_group {
            sender
        } else {
            chat
        };
        let mut card_json = if let Some(vo) = view_once_kind {
            Some(serde_json::json!({"type": "view_once", "media": vo}).to_string())
        } else {
            extract_card(
                raw_message,
                message,
                creator_jid,
                stamp,
                None,
                &[],
                &[],
                |s| self.canonical_str(s),
                self.me_pn.as_deref().or(self.me_lid.as_deref()).unwrap_or(""),
                chat,
                is_group,
            )
        };
        let mut body = if let Some(vo) = view_once_kind {
            view_once_text(vo).to_owned()
        } else {
            extract_text(message)
        };

        if body.is_empty() && card_json.as_deref().is_some_and(|c| c.contains("\"type\":\"pix\"")) {
            body = "💳 Pix".to_owned();
        }

        if body.is_empty() && media.is_none() && card_json.is_none() {
            if is_unsupported_visible_message(message) {
                if !history {
                    eprintln!(
                        "[omajim-wa] unsupported live message id={id} chat={chat} raw=[{}] base=[{}]",
                        describe_message_fields(raw_message),
                        describe_message_fields(message),
                    );
                }
                card_json = Some("{\"type\":\"unsupported\"}".to_owned());
                body = "Mensagem não suportada. Abra o WhatsApp no seu celular para vê-la.".to_owned();
            } else {
                return;
            }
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
            card_json,
            link: extract_link(message),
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

fn extract_link(msg: &wa::Message) -> Option<LinkInfo> {
    let ext = msg.extended_text_message.as_option()?;
    let url = ext.matched_text.as_deref().map(str::trim).filter(|u| !u.is_empty())?;
    let title = ext.title.as_deref().map(str::trim).unwrap_or("");
    let description = ext.description.as_deref().map(str::trim).unwrap_or("");
    if title.is_empty() && description.is_empty() {
        return None;
    }
    Some(LinkInfo {
        url: url.to_owned(),
        title: title.to_owned(),
        description: description.to_owned(),
        thumbnail: b64(ext.jpeg_thumbnail.as_deref().filter(|b| !b.is_empty())),
    })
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
    if let Some(ev) = msg.event_invite_message.as_option() {
        let name = ev
            .event_title
            .as_deref()
            .filter(|s| !s.is_empty())
            .unwrap_or("Evento");
        let mut lines = vec![format!("📅 {name}")];
        if let Some(cap) = ev.caption.as_deref().filter(|s| !s.is_empty()) {
            lines.push(cap.to_owned());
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

fn detect_view_once_media(raw: &wa::Message, base: &wa::Message) -> Option<&'static str> {
    if !raw.is_view_once() {
        return None;
    }
    if base.image_message.is_set() {
        return Some("photo");
    }
    if base.video_message.is_set() || base.ptv_message.is_set() {
        return Some("video");
    }
    if let Some(aud) = base.audio_message.as_option() {
        return Some(if aud.ptt.unwrap_or(false) { "voice" } else { "audio" });
    }
    // Non-media messages (interactive, events, buttons, etc.) can also travel
    // inside a view_once wrapper on WhatsApp; only actual media becomes a
    // view-once placeholder.
    None
}

fn view_once_text(kind: &str) -> &'static str {
    match kind {
        "photo" => "Foto de visualização única. Por privacidade, só pode ser aberta no celular.",
        "video" => "Vídeo de visualização única. Por privacidade, só pode ser aberto no celular.",
        "voice" => "Mensagem de voz de visualização única. Por privacidade, só pode ser aberta no celular.",
        "audio" => "Áudio de visualização única. Por privacidade, só pode ser aberto no celular.",
        _ => "Mensagem de visualização única. Por privacidade, só pode ser aberta no celular.",
    }
}

fn extract_reply_id(msg: &wa::Message) -> Option<String> {
    let ctx = msg
        .extended_text_message
        .as_option()
        .and_then(|m| m.context_info.as_option())
        .or_else(|| msg.image_message.as_option().and_then(|m| m.context_info.as_option()))
        .or_else(|| msg.video_message.as_option().and_then(|m| m.context_info.as_option()))
        .or_else(|| msg.document_message.as_option().and_then(|m| m.context_info.as_option()))
        .or_else(|| msg.audio_message.as_option().and_then(|m| m.context_info.as_option()))
        .or_else(|| msg.location_message.as_option().and_then(|m| m.context_info.as_option()))
        .or_else(|| msg.live_location_message.as_option().and_then(|m| m.context_info.as_option()))
        .or_else(|| msg.contact_message.as_option().and_then(|m| m.context_info.as_option()))
        .or_else(|| msg.contacts_array_message.as_option().and_then(|m| m.context_info.as_option()))
        .or_else(|| msg.event_message.as_option().and_then(|m| m.context_info.as_option()))
        .or_else(|| msg.event_invite_message.as_option().and_then(|m| m.context_info.as_option()))
        .or_else(|| {
            msg.poll_creation_message
                .as_option()
                .or(msg.poll_creation_message_v2.as_option())
                .or(msg.poll_creation_message_v3.as_option())
                .and_then(|m| m.context_info.as_option())
        });
    ctx.and_then(|c| c.stanza_id.clone()).filter(|s| !s.is_empty())
}

fn poll_choices_from_hashes(options: &[String], hashes: &[Vec<u8>]) -> Option<Vec<usize>> {
    let mut choices = Vec::new();
    for hash in hashes {
        let index = options.iter().position(|option| {
            whatsapp_rust::wacore::poll::compute_option_hash(option).as_slice() == hash.as_slice()
        })?;
        if !choices.contains(&index) {
            choices.push(index);
        }
    }
    choices.sort_unstable();
    Some(choices)
}

fn extract_any_message_secret<'a>(
    raw: &'a wa::Message,
    base: &'a wa::Message,
    extra: Option<&'a [u8]>,
) -> Option<&'a [u8]> {
    if let Some(s) = extra.filter(|s| s.len() == 32) {
        return Some(s);
    }
    let mut cur = raw;
    for _ in 0..8 {
        if let Some(s) = cur
            .message_context_info
            .as_option()
            .and_then(|c| c.message_secret.as_deref())
            .filter(|s| s.len() == 32)
        {
            return Some(s);
        }
        let next = cur
            .device_sent_message
            .as_option()
            .and_then(|w| w.message.as_option())
            .or_else(|| cur.ephemeral_message.as_option().and_then(|w| w.message.as_option()))
            .or_else(|| cur.view_once_message.as_option().and_then(|w| w.message.as_option()))
            .or_else(|| cur.view_once_message_v2.as_option().and_then(|w| w.message.as_option()))
            .or_else(|| {
                cur.view_once_message_v2_extension
                    .as_option()
                    .and_then(|w| w.message.as_option())
            })
            .or_else(|| cur.event_cover_image.as_option().and_then(|w| w.message.as_option()))
            .or_else(|| cur.group_mentioned_message.as_option().and_then(|w| w.message.as_option()))
            .or_else(|| cur.limit_sharing_message.as_option().and_then(|w| w.message.as_option()))
            .or_else(|| cur.edited_message.as_option().and_then(|w| w.message.as_option()))
            .or_else(|| cur.associated_child_message.as_option().and_then(|w| w.message.as_option()));
        match next {
            Some(inner) => cur = inner,
            None => break,
        }
    }
    base.message_context_info
        .as_option()
        .and_then(|c| c.message_secret.as_deref())
        .filter(|s| s.len() == 32)
}

fn extract_poll_secret<'a>(raw: &'a wa::Message, base: &'a wa::Message) -> Option<&'a [u8]> {
    let poll = base
        .poll_creation_message
        .as_option()
        .or(base.poll_creation_message_v2.as_option())
        .or(base.poll_creation_message_v3.as_option());
    extract_any_message_secret(raw, base, None)
        .or_else(|| poll.and_then(|p| p.enc_key.as_deref()).filter(|s| s.len() == 32))
}

fn extract_vcard_waid(vcard: &str) -> Option<String> {
    for line in vcard.lines() {
        let trimmed = line.trim();
        let upper = trimmed.to_ascii_uppercase();
        if let Some(idx) = upper.find("WAID=") {
            let rest = &trimmed[idx + 5..];
            let digits: String = rest
                .chars()
                .take_while(|c| c.is_ascii_digit())
                .collect();
            if digits.len() >= 8 {
                return Some(digits);
            }
        }
    }
    None
}

fn event_response_status(
    resp: Option<wa::message::event_response_message::EventResponseType>,
) -> &'static str {
    use wa::message::event_response_message::EventResponseType as T;
    match resp {
        Some(T::GOING) => "going",
        Some(T::NOT_GOING) => "not_going",
        Some(T::MAYBE) => "maybe",
        _ => "",
    }
}

fn format_currency_amount(currency: Option<&str>, amount_1000: Option<u64>) -> Option<String> {
    let raw = amount_1000.filter(|&v| v > 0)?;
    let cents = raw / 10;
    let whole = cents / 100;
    let frac = cents % 100;
    match currency.unwrap_or("BRL") {
        "BRL" => Some(format!("R$ {whole},{frac:02}")),
        code => Some(format!("{code} {whole}.{frac:02}")),
    }
}

fn is_paired_media_child(base: &wa::Message) -> bool {
    use wa::context_info::PairedMediaType;
    use wa::message_association::AssociationType;
    let Some(child) = base
        .associated_child_message
        .as_option()
        .and_then(|w| w.message.as_option())
    else {
        return false;
    };
    let assoc_skip = |m: &wa::Message| {
        matches!(
            m.message_context_info
                .as_option()
                .and_then(|c| c.message_association.as_option())
                .and_then(|a| a.association_type),
            Some(
                AssociationType::MOTION_PHOTO
                    | AssociationType::HD_IMAGE_DUAL_UPLOAD
                    | AssociationType::HD_VIDEO_DUAL_UPLOAD
                    | AssociationType::HEVC_VIDEO_DUAL_UPLOAD
            )
        )
    };
    let paired_skip = matches!(
        child
            .image_message
            .as_option()
            .and_then(|i| i.context_info.as_option())
            .or_else(|| child.video_message.as_option().and_then(|v| v.context_info.as_option()))
            .and_then(|c| c.paired_media_type),
        Some(
            PairedMediaType::MOTION_PHOTO_CHILD
                | PairedMediaType::HD_IMAGE_CHILD
                | PairedMediaType::HD_VIDEO_CHILD
                | PairedMediaType::HEVC_VIDEO_CHILD
        )
    );
    assoc_skip(base) || assoc_skip(child) || paired_skip
}

fn extract_event_cover(
    raw: &wa::Message,
    base: &wa::Message,
) -> Option<(String, Option<String>, Option<String>)> {
    use wa::message_association::AssociationType;

    fn find_assoc(m: &wa::Message) -> Option<&wa::MessageAssociation> {
        m.message_context_info
            .as_option()
            .and_then(|c| c.message_association.as_option())
    }
    let assoc = find_assoc(raw)
        .filter(|a| a.association_type == Some(AssociationType::EVENT_COVER_IMAGE))
        .or_else(|| {
            find_assoc(base)
                .filter(|a| a.association_type == Some(AssociationType::EVENT_COVER_IMAGE))
        });

    let inner = base
        .event_cover_image
        .as_option()
        .and_then(|w| w.message.as_option())
        .map(|m| m.get_base_message())
        .or_else(|| {
            assoc.and_then(|_| {
                base.associated_child_message
                    .as_option()
                    .and_then(|w| w.message.as_option())
                    .map(|m| m.get_base_message())
                    .or(Some(base))
            })
        })?;

    let img = inner.image_message.as_option()?;
    let parent_id = assoc
        .or_else(|| find_assoc(inner))
        .or_else(|| find_assoc(raw))
        .or_else(|| find_assoc(base))
        .and_then(|a| a.parent_message_key.as_option())
        .and_then(|k| k.id.as_deref())
        .filter(|s| !s.is_empty())?
        .to_owned();

    let thumb = b64(img.jpeg_thumbnail.as_deref().filter(|b| !b.is_empty()));
    let media_json = extract_media(inner).map(|m| m.media_json);
    eprintln!(
        "[omajim-wa] event_cover parent={parent_id} has_thumb={} has_media={}",
        thumb.is_some(),
        media_json.is_some()
    );
    Some((parent_id, thumb, media_json))
}

fn is_internal_or_ignored_message(msg: &wa::Message) -> bool {
    msg.protocol_message.is_set()
        || msg.reaction_message.is_set()
        || msg.poll_update_message.is_set()
        || msg.enc_reaction_message.is_set()
        || msg.enc_comment_message.is_set()
        || msg.enc_event_response_message.is_set()
        || msg.keep_in_chat_message.is_set()
        || msg.pin_in_chat_message.is_set()
        || msg.sender_key_distribution_message.is_set()
        || msg.fast_ratchet_key_sender_key_distribution_message.is_set()
        || msg.sticker_sync_rmr_message.is_set()
        || msg.device_sent_message.is_set()
        || msg.secret_encrypted_message.is_set()
        || msg.message_history_bundle.is_set()
        || msg.message_history_notice.is_set()
        || msg.bot_invoke_message.is_set()
        || msg.group_root_key_share.is_set()
        || msg.root_secret_distribute_message.is_set()
        || msg.poll_add_option_message.is_set()
        || msg.bot_task_message.is_set()
        || msg.status_notification_message.is_set()
        || msg.album_message.is_set()
        || msg.group_status_mention_message.is_set()
}

fn describe_message_fields(msg: &wa::Message) -> String {
    let mut parts: Vec<String> = Vec::new();
    if let Ok(serde_json::Value::Object(map)) = serde_json::to_value(msg) {
        for (k, v) in map {
            if !v.is_null() && k != "messageContextInfo" {
                parts.push(k);
            }
        }
    }
    if parts.is_empty() {
        return "unknown_or_empty".to_owned();
    }
    parts.join(",")
}

fn is_unsupported_visible_message(msg: &wa::Message) -> bool {
    if is_internal_or_ignored_message(msg) {
        return false;
    }
    let mut stripped = msg.clone();
    stripped.message_context_info = Default::default();
    stripped != wa::Message::default()
}

fn crc16_ccitt(bytes: &[u8]) -> u16 {
    let mut crc: u16 = 0xFFFF;
    for &b in bytes {
        crc ^= u16::from(b) << 8;
        for _ in 0..8 {
            if (crc & 0x8000) != 0 {
                crc = (crc << 1) ^ 0x1021;
            } else {
                crc <<= 1;
            }
        }
    }
    crc
}

fn emv_tlv(id: &str, value: &str) -> String {
    format!("{id}{:02}{value}", value.len())
}

fn sanitize_pix_ascii(input: &str, max_len: usize) -> String {
    let mut out = String::new();
    let mut prev_space = true;
    for ch in input.chars() {
        let mapped = match ch {
            'á' | 'à' | 'â' | 'ã' | 'ä' => 'a',
            'Á' | 'À' | 'Â' | 'Ã' | 'Ä' => 'A',
            'é' | 'è' | 'ê' | 'ë' => 'e',
            'É' | 'È' | 'Ê' | 'Ë' => 'E',
            'í' | 'ì' | 'î' | 'ï' => 'i',
            'Í' | 'Ì' | 'Î' | 'Ï' => 'I',
            'ó' | 'ò' | 'ô' | 'õ' | 'ö' => 'o',
            'Ó' | 'Ò' | 'Ô' | 'Õ' | 'Ö' => 'O',
            'ú' | 'ù' | 'û' | 'ü' => 'u',
            'Ú' | 'Ù' | 'Û' | 'Ü' => 'U',
            'ç' => 'c',
            'Ç' => 'C',
            'ñ' => 'n',
            'Ñ' => 'N',
            c if c.is_ascii() && (0x20..=0x7E).contains(&(c as u32)) => c,
            _ => continue,
        };
        if mapped == ' ' {
            if prev_space {
                continue;
            }
            prev_space = true;
        } else {
            prev_space = false;
        }
        if out.len() >= max_len {
            break;
        }
        out.push(mapped);
    }
    out.trim_end().to_owned()
}

fn build_pix_brcode(
    key: &str,
    merchant: Option<&str>,
    amount_decimal: Option<&str>,
    txid: Option<&str>,
    city: Option<&str>,
) -> Option<String> {
    let key = key.trim();
    if key.is_empty() {
        return None;
    }
    let gui = emv_tlv("00", "BR.GOV.BCB.PIX");
    let key_tlv = emv_tlv("01", key);
    let merchant_acct = emv_tlv("26", &format!("{gui}{key_tlv}"));
    let merchant_name = merchant
        .map(|m| sanitize_pix_ascii(m, 25))
        .filter(|s| !s.is_empty())
        .unwrap_or_else(|| "PIX".to_owned());
    let merchant_city = city
        .map(|c| sanitize_pix_ascii(c, 15))
        .filter(|s| !s.is_empty())
        .unwrap_or_else(|| "SAO PAULO".to_owned());
    let clean_txid: String = txid
        .unwrap_or("")
        .chars()
        .filter(|c| c.is_ascii_alphanumeric())
        .take(25)
        .collect();
    let txid_val = if clean_txid.is_empty() { "***" } else { &clean_txid };
    let add_data = emv_tlv("62", &emv_tlv("05", txid_val));

    let mut payload = String::new();
    payload.push_str(&emv_tlv("00", "01"));
    payload.push_str(&merchant_acct);
    payload.push_str(&emv_tlv("52", "0000"));
    payload.push_str(&emv_tlv("53", "986"));
    if let Some(amt) = amount_decimal.filter(|s| !s.is_empty()) {
        payload.push_str(&emv_tlv("54", amt));
    }
    payload.push_str(&emv_tlv("58", "BR"));
    payload.push_str(&emv_tlv("59", &merchant_name));
    payload.push_str(&emv_tlv("60", &merchant_city));
    payload.push_str(&add_data);
    payload.push_str("6304");
    let crc = crc16_ccitt(payload.as_bytes());
    payload.push_str(&format!("{crc:04X}"));
    Some(payload)
}

fn extract_pix_or_payment_card(msg: &wa::Message) -> Option<String> {
    if let Some(inter) = msg.interactive_message.as_option() {
        use wa::message::interactive_message::InteractiveMessage as Payload;
        if let Some(Payload::NativeFlowMessage(flow)) = inter.interactive_message.as_ref() {
            for btn in &flow.buttons {
                let name = btn.name.as_deref().unwrap_or("");
                if matches!(name, "payment_info" | "pix_dynamic_code" | "review_and_pay") {
                    let mut obj = serde_json::Map::new();
                    obj.insert("type".into(), serde_json::json!("pix"));
                    let mut is_pix = name.contains("pix");
                    let mut pix_key: Option<String> = None;
                    let mut pix_code: Option<String> = None;
                    let mut merchant_name: Option<String> = None;
                    let mut city_name: Option<String> = None;
                    let mut txid: Option<String> = None;
                    let mut amount_decimal: Option<String> = None;

                    if let Some(json_str) = btn.button_params_json.as_deref()
                        && let Ok(val) = serde_json::from_str::<serde_json::Value>(json_str)
                    {
                        let pick_str = |v: &serde_json::Value, field: &str| -> Option<String> {
                            v.get(field)
                                .and_then(|x| x.as_str())
                                .map(str::trim)
                                .filter(|s| !s.is_empty())
                                .map(str::to_owned)
                        };
                        if let Some(r) = pick_str(&val, "reference_id")
                            .or_else(|| val.get("order").and_then(|o| pick_str(o, "reference_id")))
                        {
                            txid = Some(r);
                        }
                        if let Some(c) = pick_str(&val, "code")
                            .or_else(|| pick_str(&val, "pix_code"))
                            .filter(|s| s.starts_with("000201"))
                        {
                            is_pix = true;
                            pix_code = Some(c);
                        }
                        if let Some(settings) = val.get("payment_settings").and_then(|v| v.as_array()) {
                            for s in settings {
                                if let Some(pix) = s.get("pix_static_code").or_else(|| s.get("pix_dynamic_code")) {
                                    is_pix = true;
                                    if let Some(k) = pick_str(pix, "key") {
                                        pix_key = Some(k);
                                    }
                                    if let Some(m) = pick_str(pix, "merchant_name") {
                                        merchant_name = Some(m);
                                    }
                                    if let Some(c) = pick_str(pix, "city") {
                                        city_name = Some(c);
                                    }
                                    if let Some(r) = pick_str(pix, "reference_id") {
                                        txid = Some(r);
                                    }
                                    if let Some(code) = pick_str(pix, "code")
                                        .or_else(|| pick_str(pix, "pix_code"))
                                        .filter(|s| s.starts_with("000201"))
                                    {
                                        pix_code = Some(code);
                                    }
                                }
                            }
                        }
                        if pix_key.is_none()
                            && let Some(k) = pick_str(&val, "key")
                        {
                            is_pix = true;
                            pix_key = Some(k);
                        }
                        if merchant_name.is_none()
                            && let Some(m) = pick_str(&val, "merchant_name")
                        {
                            merchant_name = Some(m);
                        }
                        if city_name.is_none()
                            && let Some(c) = pick_str(&val, "city")
                        {
                            city_name = Some(c);
                        }
                        let amt_node = val
                            .get("total_amount")
                            .or_else(|| val.get("order").and_then(|o| o.get("subtotal")));
                        if let Some(amt_obj) = amt_node
                            && let Some(amt) = amt_obj.get("value").and_then(|v| v.as_u64())
                            && amt > 0
                        {
                            let offset = amt_obj
                                .get("offset")
                                .and_then(|v| v.as_u64())
                                .unwrap_or(100);
                            let amount_1000 = if offset == 100 { amt.saturating_mul(10) } else { amt };
                            let currency = val.get("currency").and_then(|v| v.as_str());
                            if let Some(fmt) = format_currency_amount(currency, Some(amount_1000)) {
                                obj.insert("amount".into(), serde_json::json!(fmt));
                            }
                            if currency.unwrap_or("BRL") == "BRL" {
                                let cents = amount_1000 / 10;
                                amount_decimal = Some(format!("{}.{:02}", cents / 100, cents % 100));
                            }
                        }
                    }

                    if let Some(ref k) = pix_key {
                        obj.insert("key".into(), serde_json::json!(k));
                    }
                    if let Some(ref m) = merchant_name {
                        obj.insert("merchant".into(), serde_json::json!(m));
                    }
                    if let Some(ref t) = txid {
                        obj.insert("txid".into(), serde_json::json!(t));
                    }
                    let qr = pix_code.or_else(|| {
                        pix_key.as_deref().and_then(|k| {
                            build_pix_brcode(
                                k,
                                merchant_name.as_deref(),
                                amount_decimal.as_deref(),
                                txid.as_deref(),
                                city_name.as_deref(),
                            )
                        })
                    });
                    if let Some(q) = qr {
                        obj.insert("qr".into(), serde_json::json!(q));
                    }

                    let note = inter
                        .body
                        .as_option()
                        .and_then(|b| b.text.as_deref())
                        .filter(|s| !s.is_empty());
                    if let Some(n) = note {
                        obj.insert("note".into(), serde_json::json!(n));
                    }
                    obj.insert(
                        "title".into(),
                        serde_json::json!(if is_pix { "Pix" } else { "Pagamento" }),
                    );
                    return serde_json::to_string(&serde_json::Value::Object(obj)).ok();
                }
            }
        }
    }

    if let Some(req) = msg.request_payment_message.as_option() {
        let mut obj = serde_json::Map::new();
        obj.insert("type".into(), serde_json::json!("pix"));
        obj.insert("title".into(), serde_json::json!("Pedido de pagamento"));
        if let Some(fmt) =
            format_currency_amount(req.currency_code_iso4217.as_deref(), req.amount1000)
        {
            obj.insert("amount".into(), serde_json::json!(fmt));
        }
        if let Some(note_msg) = req.note_message.as_option() {
            let note = extract_text(note_msg.get_base_message());
            if !note.is_empty() {
                obj.insert("note".into(), serde_json::json!(note));
            }
        }
        return serde_json::to_string(&serde_json::Value::Object(obj)).ok();
    }

    if let Some(send) = msg.send_payment_message.as_option() {
        let mut obj = serde_json::Map::new();
        obj.insert("type".into(), serde_json::json!("pix"));
        obj.insert("title".into(), serde_json::json!("Envio de pagamento"));
        if let Some(note_msg) = send.note_message.as_option() {
            let note = extract_text(note_msg.get_base_message());
            if !note.is_empty() {
                obj.insert("note".into(), serde_json::json!(note));
            }
        }
        return serde_json::to_string(&serde_json::Value::Object(obj)).ok();
    }

    if let Some(inv) = msg.payment_invite_message.as_option() {
        let is_pix = inv.service_type
            == Some(wa::message::payment_invite_message::ServiceType::PIX);
        let mut obj = serde_json::Map::new();
        obj.insert("type".into(), serde_json::json!("pix"));
        obj.insert(
            "title".into(),
            serde_json::json!(if is_pix { "Pedido de Pix" } else { "Convite de pagamento" }),
        );
        return serde_json::to_string(&serde_json::Value::Object(obj)).ok();
    }

    if let Some(inv) = msg.invoice_message.as_option() {
        let mut obj = serde_json::Map::new();
        obj.insert("type".into(), serde_json::json!("pix"));
        obj.insert("title".into(), serde_json::json!("Cobrança"));
        if let Some(note) = inv.note.as_deref().filter(|s| !s.is_empty()) {
            obj.insert("note".into(), serde_json::json!(note));
        }
        return serde_json::to_string(&serde_json::Value::Object(obj)).ok();
    }

    None
}

#[allow(clippy::too_many_arguments)]
fn extract_card<F>(
    raw: &wa::Message,
    msg: &wa::Message,
    creator_jid: &str,
    stamp: i64,
    extra_secret: Option<&[u8]>,
    history_poll_updates: &[wa::PollUpdate],
    history_event_responses: &[wa::EventResponse],
    canonical: F,
    me_jid: &str,
    chat: &str,
    is_group: bool,
) -> Option<String>
where
    F: Fn(&str) -> String,
{
    if let Some(ev) = msg.event_message.as_option() {
        let name = ev
            .name
            .as_deref()
            .filter(|s| !s.is_empty())
            .unwrap_or("Evento")
            .to_owned();
        let mut obj = serde_json::Map::new();
        obj.insert("type".into(), serde_json::json!("event"));
        obj.insert("name".into(), serde_json::json!(name));
        if let Some(desc) = ev.description.as_deref().filter(|s| !s.is_empty()) {
            obj.insert("description".into(), serde_json::json!(desc));
        }
        if let Some(start) = ev.start_time.filter(|&t| t > 0) {
            obj.insert("start".into(), serde_json::json!(normalize_unix_ts(start as u64)));
        }
        if let Some(end) = ev.end_time.filter(|&t| t > 0) {
            obj.insert("end".into(), serde_json::json!(normalize_unix_ts(end as u64)));
        }
        obj.insert("canceled".into(), serde_json::json!(ev.is_canceled.unwrap_or(false)));
        if let Some(link) = ev.join_link.as_deref().filter(|s| !s.is_empty()) {
            obj.insert("join_link".into(), serde_json::json!(link));
        }
        if ev.is_schedule_call == Some(true) {
            obj.insert("is_call".into(), serde_json::json!(true));
        }
        if let Some(loc) = ev.location.as_option() {
            if let Some(ln) = loc.name.as_deref().filter(|s| !s.is_empty()) {
                obj.insert("location_name".into(), serde_json::json!(ln));
            }
            if let Some(la) = loc.address.as_deref().filter(|s| !s.is_empty()) {
                obj.insert("location_address".into(), serde_json::json!(la));
            }
            let lat = loc.degrees_latitude.unwrap_or(0.0);
            let lon = loc.degrees_longitude.unwrap_or(0.0);
            if lat != 0.0 || lon != 0.0 {
                obj.insert("lat".into(), serde_json::json!(lat));
                obj.insert("lon".into(), serde_json::json!(lon));
            }
        }
        if !creator_jid.is_empty() {
            obj.insert("creator".into(), serde_json::json!(creator_jid));
        }
        if let Some(sec) = b64(extract_any_message_secret(raw, msg, extra_secret)) {
            obj.insert("secret".into(), serde_json::json!(sec));
        }
        let mut responses = serde_json::Map::new();
        for er in history_event_responses {
            let Some(key) = er.event_response_message_key.as_option() else {
                continue;
            };
            let Some(rm) = er.event_response_message.as_option() else {
                continue;
            };
            let st = event_response_status(rm.response);
            if st.is_empty() {
                continue;
            }
            let from_me = key.from_me.unwrap_or(false);
            let who = if from_me {
                me_jid.to_owned()
            } else {
                let raw_who = key
                    .participant
                    .as_deref()
                    .filter(|s| !s.is_empty())
                    .or_else(|| (!is_group).then_some(chat));
                match raw_who {
                    Some(s) => canonical(s),
                    None => continue,
                }
            };
            if !who.is_empty() {
                responses.insert(who, serde_json::json!(st));
            }
        }
        obj.insert("responses".into(), serde_json::Value::Object(responses));
        eprintln!(
            "[omajim-wa] event card chat={chat} name={name:?} has_secret={} start={:?} hist_responses={}",
            obj.contains_key("secret"),
            ev.start_time,
            history_event_responses.len(),
        );
        return serde_json::to_string(&serde_json::Value::Object(obj)).ok();
    }

    if let Some(ev) = msg.event_invite_message.as_option() {
        let name = ev
            .event_title
            .as_deref()
            .filter(|s| !s.is_empty())
            .unwrap_or("Evento")
            .to_owned();
        let mut obj = serde_json::Map::new();
        obj.insert("type".into(), serde_json::json!("event"));
        obj.insert("invite".into(), serde_json::json!(true));
        obj.insert("name".into(), serde_json::json!(name));
        if let Some(cap) = ev.caption.as_deref().filter(|s| !s.is_empty()) {
            obj.insert("description".into(), serde_json::json!(cap));
        }
        if let Some(start) = ev.start_time.filter(|&t| t > 0) {
            obj.insert("start".into(), serde_json::json!(normalize_unix_ts(start as u64)));
        }
        if let Some(end) = ev.end_time.filter(|&t| t > 0) {
            obj.insert("end".into(), serde_json::json!(normalize_unix_ts(end as u64)));
        }
        obj.insert("canceled".into(), serde_json::json!(ev.is_canceled.unwrap_or(false)));
        if let Some(link) = ev.call_link.as_deref().filter(|s| !s.is_empty()) {
            obj.insert("join_link".into(), serde_json::json!(link));
            obj.insert("is_call".into(), serde_json::json!(true));
        }
        if let Some(thumb) = b64(ev.jpeg_thumbnail.as_deref().filter(|b| !b.is_empty())) {
            obj.insert("thumbnail".into(), serde_json::json!(thumb));
        }
        if !creator_jid.is_empty() {
            obj.insert("creator".into(), serde_json::json!(creator_jid));
        }
        if let Some(sec) = b64(extract_any_message_secret(raw, msg, extra_secret)) {
            obj.insert("secret".into(), serde_json::json!(sec));
        }
        let mut responses = serde_json::Map::new();
        for er in history_event_responses {
            let Some(key) = er.event_response_message_key.as_option() else {
                continue;
            };
            let Some(rm) = er.event_response_message.as_option() else {
                continue;
            };
            let st = event_response_status(rm.response);
            if st.is_empty() {
                continue;
            }
            let from_me = key.from_me.unwrap_or(false);
            let who = if from_me {
                me_jid.to_owned()
            } else {
                let raw_who = key
                    .participant
                    .as_deref()
                    .filter(|s| !s.is_empty())
                    .or_else(|| (!is_group).then_some(chat));
                match raw_who {
                    Some(s) => canonical(s),
                    None => continue,
                }
            };
            if !who.is_empty() {
                responses.insert(who, serde_json::json!(st));
            }
        }
        obj.insert("responses".into(), serde_json::Value::Object(responses));
        eprintln!(
            "[omajim-wa] event_invite card chat={chat} name={name:?} has_secret={} creator={creator_jid} event_id={:?} start={:?} hist_responses={}",
            obj.contains_key("secret"),
            ev.event_id,
            ev.start_time,
            history_event_responses.len(),
        );
        return serde_json::to_string(&serde_json::Value::Object(obj)).ok();
    }

    if msg.placeholder_message.is_set() {
        return Some("{\"type\":\"phone_only\"}".to_owned());
    }

    if let Some(pix) = extract_pix_or_payment_card(msg) {
        return Some(pix);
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
            .unwrap_or("Enquete")
            .to_owned();
        let options: Vec<String> = poll
            .options
            .iter()
            .filter_map(|opt| opt.option_name.as_deref().filter(|s| !s.is_empty()).map(str::to_owned))
            .collect();
        let selectable = poll.selectable_options_count.unwrap_or(0) as usize;
        let secret = b64(
            extra_secret
                .filter(|s| s.len() == 32)
                .or_else(|| extract_poll_secret(raw, msg)),
        );
        eprintln!(
            "[omajim-wa] poll card chat={chat} creator={creator_jid} has_secret={} raw_ctx={} base_ctx={} enc_key={} extra={} hist_votes={}",
            secret.is_some(),
            raw.message_context_info.as_option().and_then(|c| c.message_secret.as_deref()).map(|s| s.len()).unwrap_or(0),
            msg.message_context_info.as_option().and_then(|c| c.message_secret.as_deref()).map(|s| s.len()).unwrap_or(0),
            poll.enc_key.as_deref().map(|s| s.len()).unwrap_or(0),
            extra_secret.map(|s| s.len()).unwrap_or(0),
            history_poll_updates.len(),
        );

        let mut votes = serde_json::Map::new();
        for upd in history_poll_updates {
            let Some(key) = upd.poll_update_message_key.as_option() else {
                continue;
            };
            let Some(vote) = upd.vote.as_option() else {
                continue;
            };
            let Some(choices) = poll_choices_from_hashes(&options, &vote.selected_options) else {
                continue;
            };
            let from_me = key.from_me.unwrap_or(false);
            let voter = if from_me {
                me_jid.to_owned()
            } else {
                let raw_sender = key
                    .participant
                    .as_deref()
                    .filter(|s| !s.is_empty())
                    .or_else(|| (!is_group).then_some(chat));
                match raw_sender {
                    Some(s) => canonical(s),
                    None => continue,
                }
            };
            if !voter.is_empty() {
                votes.insert(voter, serde_json::json!(choices));
            }
        }

        let mut obj = serde_json::Map::new();
        obj.insert("type".into(), serde_json::json!("poll"));
        obj.insert("question".into(), serde_json::json!(question));
        obj.insert("options".into(), serde_json::json!(options));
        obj.insert("selectable".into(), serde_json::json!(selectable));
        if !creator_jid.is_empty() {
            obj.insert("creator".into(), serde_json::json!(creator_jid));
        }
        if let Some(sec) = secret {
            obj.insert("secret".into(), serde_json::json!(sec));
        }
        obj.insert("votes".into(), serde_json::Value::Object(votes));
        return serde_json::to_string(&serde_json::Value::Object(obj)).ok();
    }

    if let Some(live) = msg.live_location_message.as_option() {
        let mut obj = serde_json::Map::new();
        obj.insert("type".into(), serde_json::json!("live_location"));
        obj.insert("lat".into(), serde_json::json!(live.degrees_latitude.unwrap_or(0.0)));
        obj.insert("lon".into(), serde_json::json!(live.degrees_longitude.unwrap_or(0.0)));
        if let Some(cap) = live.caption.as_deref().filter(|s| !s.is_empty()) {
            obj.insert("caption".into(), serde_json::json!(cap));
        }
        if let Some(acc) = live.accuracy_in_meters {
            obj.insert("accuracy".into(), serde_json::json!(acc));
        }
        if let Some(spd) = live.speed_in_mps {
            obj.insert("speed".into(), serde_json::json!(spd));
        }
        if let Some(seq) = live.sequence_number {
            obj.insert("sequence".into(), serde_json::json!(seq));
        }
        obj.insert("updated".into(), serde_json::json!(stamp));
        obj.insert("ended".into(), serde_json::json!(false));
        obj.insert("newer_on_phone".into(), serde_json::json!(false));
        if let Some(ref_id) = live
            .context_info
            .as_option()
            .and_then(|c| c.stanza_id.as_deref())
            .filter(|s| !s.is_empty())
        {
            obj.insert("ref_id".into(), serde_json::json!(ref_id));
        }
        if let Some(thumb) = b64(live.jpeg_thumbnail.as_deref().filter(|b| !b.is_empty())) {
            obj.insert("thumbnail".into(), serde_json::json!(thumb));
        }
        return serde_json::to_string(&serde_json::Value::Object(obj)).ok();
    }

    if let Some(loc) = msg.location_message.as_option() {
        let is_live = loc.is_live == Some(true);
        let mut obj = serde_json::Map::new();
        obj.insert(
            "type".into(),
            serde_json::json!(if is_live { "live_location" } else { "location" }),
        );
        obj.insert("lat".into(), serde_json::json!(loc.degrees_latitude.unwrap_or(0.0)));
        obj.insert("lon".into(), serde_json::json!(loc.degrees_longitude.unwrap_or(0.0)));
        if let Some(name) = loc.name.as_deref().filter(|s| !s.is_empty()) {
            obj.insert("name".into(), serde_json::json!(name));
        }
        if let Some(addr) = loc.address.as_deref().filter(|s| !s.is_empty()) {
            obj.insert("address".into(), serde_json::json!(addr));
        }
        if is_live {
            if let Some(acc) = loc.accuracy_in_meters {
                obj.insert("accuracy".into(), serde_json::json!(acc));
            }
            if let Some(spd) = loc.speed_in_mps {
                obj.insert("speed".into(), serde_json::json!(spd));
            }
            obj.insert("updated".into(), serde_json::json!(stamp));
            obj.insert("ended".into(), serde_json::json!(false));
            obj.insert("newer_on_phone".into(), serde_json::json!(false));
        }
        if let Some(thumb) = b64(loc.jpeg_thumbnail.as_deref().filter(|b| !b.is_empty())) {
            obj.insert("thumbnail".into(), serde_json::json!(thumb));
        }
        return serde_json::to_string(&serde_json::Value::Object(obj)).ok();
    }

    if let Some(contact) = msg.contact_message.as_option() {
        let name = contact
            .display_name
            .as_deref()
            .map(str::trim)
            .filter(|s| !s.is_empty())
            .unwrap_or("Contato");
        let phones = contact
            .vcard
            .as_deref()
            .map(extract_vcard_phones)
            .unwrap_or_default();
        let waid = contact.vcard.as_deref().and_then(extract_vcard_waid);
        let mut c = serde_json::Map::new();
        c.insert("name".into(), serde_json::json!(name));
        c.insert("phones".into(), serde_json::json!(phones));
        if let Some(w) = waid {
            c.insert("waid".into(), serde_json::json!(w));
        }
        return serde_json::to_string(&serde_json::json!({
            "type": "contact",
            "contacts": [serde_json::Value::Object(c)],
        }))
        .ok();
    }

    if let Some(contacts) = msg.contacts_array_message.as_option() {
        let mut list = Vec::new();
        for item in &contacts.contacts {
            let name = item
                .display_name
                .as_deref()
                .map(str::trim)
                .filter(|s| !s.is_empty())
                .unwrap_or("Contato");
            let phones = item
                .vcard
                .as_deref()
                .map(extract_vcard_phones)
                .unwrap_or_default();
            let waid = item.vcard.as_deref().and_then(extract_vcard_waid);
            let mut c = serde_json::Map::new();
            c.insert("name".into(), serde_json::json!(name));
            c.insert("phones".into(), serde_json::json!(phones));
            if let Some(w) = waid {
                c.insert("waid".into(), serde_json::json!(w));
            }
            list.push(serde_json::Value::Object(c));
        }
        if !list.is_empty() {
            return serde_json::to_string(&serde_json::json!({
                "type": "contact",
                "contacts": list,
            }))
            .ok();
        }
    }

    None
}

fn b64(bytes: Option<&[u8]>) -> Option<String> {
    bytes.map(|b| base64::engine::general_purpose::STANDARD.encode(b))
}

fn is_animated_webp(bytes: &[u8]) -> bool {
    if bytes.len() < 12 || &bytes[0..4] != b"RIFF" || &bytes[8..12] != b"WEBP" {
        return false;
    }
    let mut pos = 12;
    while pos + 8 <= bytes.len() {
        let id = &bytes[pos..pos + 4];
        let size = u32::from_le_bytes([
            bytes[pos + 4],
            bytes[pos + 5],
            bytes[pos + 6],
            bytes[pos + 7],
        ]) as usize;
        if id == b"ANIM" {
            return true;
        }
        let Some(next) = pos.checked_add(8).and_then(|p| p.checked_add(size)).and_then(|p| p.checked_add(size & 1)) else {
            break;
        };
        pos = next;
    }
    false
}

fn unwrap_message(raw: &wa::Message) -> &wa::Message {
    let mut msg = raw.get_base_message();
    for _ in 0..6 {
        let next = msg
            .event_cover_image
            .as_option()
            .and_then(|w| w.message.as_option())
            .or_else(|| {
                msg.group_mentioned_message
                    .as_option()
                    .and_then(|w| w.message.as_option())
            })
            .or_else(|| {
                msg.limit_sharing_message
                    .as_option()
                    .and_then(|w| w.message.as_option())
            })
            .or_else(|| {
                msg.spoiler_message
                    .as_option()
                    .and_then(|w| w.message.as_option())
            })
            .or_else(|| {
                msg.poll_creation_message_v4
                    .as_option()
                    .and_then(|w| w.message.as_option())
            })
            .or_else(|| {
                msg.poll_creation_option_image_message
                    .as_option()
                    .and_then(|w| w.message.as_option())
            })
            .or_else(|| {
                msg.question_message
                    .as_option()
                    .and_then(|w| w.message.as_option())
            })
            .or_else(|| {
                msg.question_reply_message
                    .as_option()
                    .and_then(|w| w.message.as_option())
            })
            .or_else(|| {
                msg.bot_forwarded_message
                    .as_option()
                    .and_then(|w| w.message.as_option())
            })
            .or_else(|| {
                msg.audio_sticker_message
                    .as_option()
                    .and_then(|w| w.message.as_option())
            })
            .or_else(|| {
                msg.lottie_sticker_message
                    .as_option()
                    .and_then(|w| w.message.as_option())
            })
            .or_else(|| {
                msg.associated_child_message
                    .as_option()
                    .and_then(|w| w.message.as_option())
            });
        match next {
            Some(inner) => msg = inner.get_base_message(),
            None => break,
        }
    }
    msg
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
            animated: None,
            audio: None,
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
            animated: None,
            audio: None,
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
            seconds: vid.seconds.filter(|&s| s > 0),
            waveform: None,
            animated: None,
            audio: None,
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
        let paired_audio = match stk.audio.as_ref() {
            Some(wa::message::sticker_message::Audio::AudioMessage(aud)) => Some(aud.as_ref()),
            _ => msg.audio_message.as_option(),
        };
        let audio_desc = paired_audio.map(|aud| {
            Box::new(DownloadDescriptor {
                kind: "audio".to_owned(),
                direct_path: aud.direct_path.clone(),
                url: aud.url.clone(),
                media_key: b64(aud.media_key.as_deref()),
                file_sha256: b64(aud.file_sha256.as_deref()),
                file_enc_sha256: b64(aud.file_enc_sha256.as_deref()),
                file_length: aud.file_length,
                thumbnail: None,
                ptt: Some(false),
                seconds: aud.seconds.filter(|&s| s > 0),
                waveform: None,
                animated: None,
                audio: None,
            })
        });
        let desc = DownloadDescriptor {
            kind: "sticker".to_owned(),
            direct_path: stk.direct_path.clone(),
            url: stk.url.clone(),
            media_key: b64(stk.media_key.as_deref()),
            file_sha256: b64(stk.file_sha256.as_deref()),
            file_enc_sha256: b64(stk.file_enc_sha256.as_deref()),
            file_length: stk.file_length,
            thumbnail: b64(stk.png_thumbnail.as_deref().filter(|b| !b.is_empty())),
            ptt: None,
            seconds: None,
            waveform: None,
            animated: stk.is_animated,
            audio: audio_desc,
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
            animated: None,
            audio: None,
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
