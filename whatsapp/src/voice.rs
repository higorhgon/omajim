//! WhatsApp voice-message decoding (OGG/Opus), waveform extraction,
//! pitch-preserving WSOLA speed-up, and cross-platform playback via tinyaudio.

use std::io::Cursor;
use std::path::Path;
use std::sync::atomic::{AtomicBool, AtomicUsize, Ordering};
use std::sync::{Arc, Mutex};
use std::time::Duration;

use tinyaudio::prelude::*;

pub const RATE: u32 = 48_000;
const LONGEST_PACKET: usize = 5760 * 2;
pub const BARS: usize = 64;

/// Decodes an OGG/Opus file into mono 48 kHz f32 samples.
pub fn decode_ogg_opus(bytes: &[u8]) -> Result<Vec<f32>, String> {
    let bytes = without_stray_first_pages(bytes);
    let mut reader = ogg::PacketReader::new(Cursor::new(&bytes[..]));
    let mut stream: Option<OpusStream> = None;
    let mut out = Vec::new();
    let mut scratch = vec![0f32; LONGEST_PACKET];
    loop {
        let packet = match reader.read_packet() {
            Ok(Some(packet)) => packet,
            Ok(None) => break,
            Err(error) => return Err(format!("bad OGG stream: {error}")),
        };
        let Some(current) = stream.as_mut() else {
            stream = Some(OpusStream::open(&packet.data)?);
            continue;
        };
        if !current.tagged {
            current.tagged = true;
            continue;
        }
        let frames = current
            .decoder
            .decode_float(&packet.data, &mut scratch, false)
            .map_err(|error| format!("bad Opus packet: {error}"))?;
        let decoded = &scratch[..frames * current.channels];
        let mono: Vec<f32> = if current.channels == 2 {
            decoded
                .chunks_exact(2)
                .map(|c| (c[0] + c[1]) * 0.5)
                .collect()
        } else {
            decoded.to_vec()
        };
        let skip = current.skip.min(mono.len());
        current.skip -= skip;
        out.extend_from_slice(&mono[skip..]);
    }
    if stream.is_none() {
        return Err("not an OGG stream".to_owned());
    }
    Ok(out)
}

/// Drops repeated beginning-of-stream pages some phones write mid-file.
fn without_stray_first_pages(bytes: &[u8]) -> std::borrow::Cow<'_, [u8]> {
    const HEADER: usize = 27;
    const BEGINS_STREAM: u8 = 0x02;
    let mut begun = std::collections::HashSet::new();
    let mut strays = Vec::new();
    let mut at = 0;
    while let Some(header) = bytes.get(at..at + HEADER) {
        if !header.starts_with(b"OggS") {
            break;
        }
        let segments = usize::from(header[26]);
        let Some(lacing) = bytes.get(at + HEADER..at + HEADER + segments) else {
            break;
        };
        let end = at + HEADER + segments + lacing.iter().map(|&l| usize::from(l)).sum::<usize>();
        let serial = u32::from_le_bytes([header[14], header[15], header[16], header[17]]);
        if header[5] & BEGINS_STREAM != 0 && !begun.insert(serial) {
            strays.push(at..end.min(bytes.len()));
        }
        at = end;
    }
    if strays.is_empty() {
        return std::borrow::Cow::Borrowed(bytes);
    }
    let mut kept = Vec::with_capacity(bytes.len());
    let mut from = 0;
    for stray in strays {
        kept.extend_from_slice(&bytes[from..stray.start]);
        from = stray.end;
    }
    kept.extend_from_slice(&bytes[from..]);
    std::borrow::Cow::Owned(kept)
}

struct OpusStream {
    decoder: opus::Decoder,
    channels: usize,
    skip: usize,
    tagged: bool,
}

impl OpusStream {
    fn open(head: &[u8]) -> Result<Self, String> {
        let head = head
            .strip_prefix(b"OpusHead")
            .ok_or_else(|| "not an Opus stream".to_owned())?;
        if head.len() < 11 {
            return Err("truncated Opus header".to_owned());
        }
        let channels = usize::from(head[1]);
        let skip = usize::from(u16::from_le_bytes([head[2], head[3]]));
        let layout = match channels {
            1 => opus::Channels::Mono,
            2 => opus::Channels::Stereo,
            other => return Err(format!("{other} channels")),
        };
        let decoder = opus::Decoder::new(RATE, layout).map_err(|error| error.to_string())?;
        Ok(Self {
            decoder,
            channels,
            skip,
            tagged: false,
        })
    }
}

/// Builds 64 normalized 0..=100 waveform bars from mono samples.
pub fn waveform_bars(samples: &[f32]) -> Vec<u8> {
    if samples.is_empty() {
        return vec![0; BARS];
    }
    let slice = samples.len().div_ceil(BARS);
    let loudness: Vec<f32> = samples
        .chunks(slice)
        .map(|chunk| (chunk.iter().map(|s| s * s).sum::<f32>() / chunk.len() as f32).sqrt())
        .collect();
    let loudest = loudness.iter().copied().fold(0.0f32, f32::max);
    let mut bars: Vec<u8> = loudness
        .iter()
        .map(|value| {
            if loudest > 0.0 {
                (value / loudest * 100.0).round() as u8
            } else {
                0
            }
        })
        .collect();
    bars.resize(BARS, 0);
    bars
}

/// Pitch-preserving WSOLA time-compression for voice playback speeds > 1.0x.
pub fn speed_up(samples: &[f32], factor: f32) -> Vec<f32> {
    const FRAME: usize = 2048;
    const HOP: usize = FRAME / 4;
    const SEARCH: usize = 448;
    const STEP: usize = 8;

    if !(factor.is_finite() && factor > 1.01) {
        return samples.to_vec();
    }
    let target = ((samples.len() as f64) / f64::from(factor)).round() as usize;
    if samples.len() < FRAME * 2 {
        let last = samples.len().saturating_sub(1);
        return (0..target)
            .map(|i| samples[(((i as f64) * f64::from(factor)) as usize).min(last)])
            .collect();
    }
    let dec: Vec<f32> = (0..samples.len() / STEP)
        .map(|i| {
            let start = i * STEP;
            samples[start..start + STEP].iter().sum::<f32>() / STEP as f32
        })
        .collect();
    let window: Vec<f32> = (0..FRAME)
        .map(|i| (std::f32::consts::PI * i as f32 / FRAME as f32).sin().powi(2))
        .collect();
    let analysis_hop = ((HOP as f64) * f64::from(factor)).round() as usize;

    let mut out = vec![0.0f32; target + FRAME];
    let mut weight = vec![0.0f32; target + FRAME];
    let mut nominal = 0usize;
    let mut written = 0usize;
    let mut previous: Option<usize> = None;

    while written + FRAME <= out.len() {
        let frame_end = (nominal + FRAME + SEARCH).min(samples.len());
        let last_start = samples.len() - FRAME;
        let read = if frame_end < samples.len() {
            nominal
        } else {
            last_start
        };
        let chosen = previous
            .filter(|_| read + FRAME + SEARCH <= samples.len())
            .map(|prev| {
                let width = FRAME / STEP;
                let template = prev / STEP + HOP / STEP;
                let centre = read / STEP;
                let reach = SEARCH / STEP;
                let shift = if template + width <= dec.len()
                    && centre >= reach
                    && centre + reach + width <= dec.len()
                {
                    let mut best = 0isize;
                    let mut best_score = f32::NEG_INFINITY;
                    for s in -(reach as isize)..=(reach as isize) {
                        let at = (centre as isize + s) as usize;
                        let mut dot = 0.0f32;
                        let mut left = 0.0f32;
                        let mut right = 0.0f32;
                        for i in 0..width {
                            let a = dec[at + i];
                            let b = dec[template + i];
                            dot += a * b;
                            left += a * a;
                            right += b * b;
                        }
                        let score = dot / (left * right).sqrt().max(1e-9);
                        if score > best_score {
                            best_score = score;
                            best = s * STEP as isize;
                        }
                    }
                    best
                } else {
                    0
                };
                (read as isize + shift).clamp(0, last_start as isize) as usize
            })
            .unwrap_or(read.min(last_start));
        for i in 0..FRAME {
            out[written + i] += samples[chosen + i] * window[i];
            weight[written + i] += window[i];
        }
        previous = Some(chosen);
        written += HOP;
        if read == last_start {
            break;
        }
        nominal += analysis_hop;
    }
    for i in 0..out.len() {
        out[i] /= weight[i].max(1e-3);
    }
    out.truncate(target);
    out
}

pub fn analyze_file(path: &Path) -> Option<(u32, Vec<u8>)> {
    let bytes = std::fs::read(path).ok()?;
    let samples = decode_ogg_opus(&bytes).ok()?;
    let seconds = ((samples.len() as f64 / f64::from(RATE)).round() as u32).max(1);
    let bars = waveform_bars(&samples);
    Some((seconds, bars))
}

#[derive(Clone)]
pub struct VoiceUpdate {
    pub id: String,
    pub state: &'static str,
    pub position_ms: i64,
    pub duration_ms: i64,
    pub speed: f32,
    pub waveform: Option<Vec<u8>>,
}

struct PlaybackShared {
    buffer: Vec<f32>,
    cursor: AtomicUsize,
    paused: AtomicBool,
    finished: AtomicBool,
}

struct ActiveClip {
    id: String,
    samples: Arc<Vec<f32>>,
    waveform: Vec<u8>,
    duration_ms: i64,
    speed: f32,
    shared: Arc<PlaybackShared>,
    device: Option<OutputDevice>,
    ticker_stop: Arc<AtomicBool>,
}

pub struct VoicePlayer {
    active: Option<ActiveClip>,
    speed: f32,
    on_update: Arc<dyn Fn(VoiceUpdate) + Send + Sync>,
}

impl VoicePlayer {
    pub fn new(on_update: Arc<dyn Fn(VoiceUpdate) + Send + Sync>) -> Self {
        Self {
            active: None,
            speed: 1.0,
            on_update,
        }
    }

    pub fn toggle(&mut self, id: &str, path: &Path, requested_speed: f32) -> Result<(), String> {
        let speed = sanitize_speed(requested_speed);
        self.speed = speed;
        if let Some(clip) = self.active.as_mut()
            && clip.id == id
        {
            if clip.shared.finished.load(Ordering::Relaxed) {
                return self.restart_current(0.0, speed);
            }
            let was_paused = clip.shared.paused.load(Ordering::Relaxed);
            if was_paused {
                let frac = current_fraction(clip);
                return self.restart_current(frac, speed);
            } else {
                clip.shared.paused.store(true, Ordering::Relaxed);
                clip.ticker_stop.store(true, Ordering::Relaxed);
                if let Some(mut dev) = clip.device.take() {
                    dev.close();
                }
                let pos = current_position_ms(clip);
                (self.on_update)(VoiceUpdate {
                    id: clip.id.clone(),
                    state: "paused",
                    position_ms: pos,
                    duration_ms: clip.duration_ms,
                    speed: clip.speed,
                    waveform: None,
                });
                return Ok(());
            }
        }
        self.load_and_play(id, path, 0.0, speed)
    }

    pub fn seek(&mut self, id: &str, path: &Path, fraction: f32, requested_speed: f32) -> Result<(), String> {
        let speed = sanitize_speed(requested_speed);
        self.speed = speed;
        let frac = fraction.clamp(0.0, 1.0);
        if self.active.as_ref().is_some_and(|c| c.id == id) {
            return self.restart_current(frac, speed);
        }
        self.load_and_play(id, path, frac, speed)
    }

    pub fn set_speed(&mut self, requested_speed: f32) -> Result<(), String> {
        let speed = sanitize_speed(requested_speed);
        self.speed = speed;
        let Some(clip) = self.active.as_ref() else {
            return Ok(());
        };
        if (clip.speed - speed).abs() < 0.01 {
            return Ok(());
        }
        let frac = current_fraction(clip);
        let was_paused = clip.shared.paused.load(Ordering::Relaxed)
            || clip.shared.finished.load(Ordering::Relaxed);
        if was_paused {
            if let Some(clip) = self.active.as_mut() {
                clip.speed = speed;
                let pos = current_position_ms(clip);
                (self.on_update)(VoiceUpdate {
                    id: clip.id.clone(),
                    state: if clip.shared.finished.load(Ordering::Relaxed) { "idle" } else { "paused" },
                    position_ms: pos,
                    duration_ms: clip.duration_ms,
                    speed,
                    waveform: None,
                });
            }
            return Ok(());
        }
        self.restart_current(frac, speed)
    }

    pub fn stop(&mut self) {
        if let Some(mut clip) = self.active.take() {
            clip.shared.paused.store(true, Ordering::Relaxed);
            clip.ticker_stop.store(true, Ordering::Relaxed);
            if let Some(mut dev) = clip.device.take() {
                dev.close();
            }
            (self.on_update)(VoiceUpdate {
                id: clip.id,
                state: "idle",
                position_ms: 0,
                duration_ms: clip.duration_ms,
                speed: self.speed,
                waveform: None,
            });
        }
    }

    fn load_and_play(&mut self, id: &str, path: &Path, fraction: f32, speed: f32) -> Result<(), String> {
        self.stop();
        let bytes = std::fs::read(path).map_err(|e| format!("Could not read audio: {e}"))?;
        let samples = Arc::new(decode_ogg_opus(&bytes)?);
        let duration_ms = ((samples.len() as f64 / f64::from(RATE)) * 1000.0).round() as i64;
        let bars = waveform_bars(&samples);
        let buffer = if speed > 1.01 {
            speed_up(&samples, speed)
        } else {
            (*samples).clone()
        };
        let start_idx = ((fraction.clamp(0.0, 1.0) * buffer.len() as f32) as usize).min(buffer.len());
        let shared = Arc::new(PlaybackShared {
            buffer,
            cursor: AtomicUsize::new(start_idx),
            paused: AtomicBool::new(false),
            finished: AtomicBool::new(false),
        });
        let (device, ticker_stop) = self.spawn_output(id, duration_ms, speed, Arc::clone(&shared))?;
        let pos = ((fraction.clamp(0.0, 1.0) as f64) * duration_ms as f64).round() as i64;
        (self.on_update)(VoiceUpdate {
            id: id.to_owned(),
            state: "playing",
            position_ms: pos,
            duration_ms,
            speed,
            waveform: Some(bars.clone()),
        });
        self.active = Some(ActiveClip {
            id: id.to_owned(),
            samples,
            waveform: bars,
            duration_ms,
            speed,
            shared,
            device: Some(device),
            ticker_stop,
        });
        Ok(())
    }

    fn restart_current(&mut self, fraction: f32, speed: f32) -> Result<(), String> {
        let Some(mut old) = self.active.take() else {
            return Ok(());
        };
        old.shared.paused.store(true, Ordering::Relaxed);
        old.ticker_stop.store(true, Ordering::Relaxed);
        if let Some(mut dev) = old.device.take() {
            dev.close();
        }
        let buffer = if speed > 1.01 {
            speed_up(&old.samples, speed)
        } else {
            (*old.samples).clone()
        };
        let start_idx = ((fraction.clamp(0.0, 1.0) * buffer.len() as f32) as usize).min(buffer.len());
        let shared = Arc::new(PlaybackShared {
            buffer,
            cursor: AtomicUsize::new(start_idx),
            paused: AtomicBool::new(false),
            finished: AtomicBool::new(false),
        });
        let (device, ticker_stop) =
            self.spawn_output(&old.id, old.duration_ms, speed, Arc::clone(&shared))?;
        let pos = ((fraction.clamp(0.0, 1.0) as f64) * old.duration_ms as f64).round() as i64;
        (self.on_update)(VoiceUpdate {
            id: old.id.clone(),
            state: "playing",
            position_ms: pos,
            duration_ms: old.duration_ms,
            speed,
            waveform: None,
        });
        self.active = Some(ActiveClip {
            id: old.id,
            samples: old.samples,
            waveform: old.waveform,
            duration_ms: old.duration_ms,
            speed,
            shared,
            device: Some(device),
            ticker_stop,
        });
        Ok(())
    }

    fn spawn_output(
        &self,
        id: &str,
        duration_ms: i64,
        speed: f32,
        shared: Arc<PlaybackShared>,
    ) -> Result<(OutputDevice, Arc<AtomicBool>), String> {
        let params = OutputDeviceParameters {
            channels_count: 2,
            sample_rate: RATE as usize,
            channel_sample_count: 960,
        };
        let cb_shared = Arc::clone(&shared);
        let device = run_output_device(params, move |data| {
            if cb_shared.paused.load(Ordering::Relaxed) || cb_shared.finished.load(Ordering::Relaxed) {
                data.fill(0.0);
                return;
            }
            let buf = &cb_shared.buffer;
            let mut pos = cb_shared.cursor.load(Ordering::Relaxed);
            for frame in data.chunks_exact_mut(2) {
                if pos < buf.len() {
                    let s = buf[pos];
                    frame[0] = s;
                    frame[1] = s;
                    pos += 1;
                } else {
                    frame[0] = 0.0;
                    frame[1] = 0.0;
                    cb_shared.finished.store(true, Ordering::Relaxed);
                }
            }
            cb_shared.cursor.store(pos, Ordering::Relaxed);
        })
        .map_err(|e| format!("Could not open audio output: {e}"))?;

        let ticker_stop = Arc::new(AtomicBool::new(false));
        let stop_flag = Arc::clone(&ticker_stop);
        let cb = Arc::clone(&self.on_update);
        let msg_id = id.to_owned();
        let tick_shared = Arc::clone(&shared);
        let _ = std::thread::Builder::new()
            .name("omajim-voice-tick".to_owned())
            .spawn(move || {
                let total_len = tick_shared.buffer.len().max(1);
                while !stop_flag.load(Ordering::Relaxed) {
                    std::thread::sleep(Duration::from_millis(60));
                    if stop_flag.load(Ordering::Relaxed) {
                        break;
                    }
                    if tick_shared.finished.load(Ordering::Relaxed) {
                        cb(VoiceUpdate {
                            id: msg_id.clone(),
                            state: "finished",
                            position_ms: duration_ms,
                            duration_ms,
                            speed,
                            waveform: None,
                        });
                        break;
                    }
                    let pos = tick_shared.cursor.load(Ordering::Relaxed).min(total_len);
                    let pos_ms = ((pos as f64 / total_len as f64) * duration_ms as f64).round() as i64;
                    cb(VoiceUpdate {
                        id: msg_id.clone(),
                        state: "playing",
                        position_ms: pos_ms,
                        duration_ms,
                        speed,
                        waveform: None,
                    });
                }
            });
        Ok((device, ticker_stop))
    }
}

fn sanitize_speed(speed: f32) -> f32 {
    if !speed.is_finite() || speed < 1.0 {
        1.0
    } else if speed < 1.25 {
        1.0
    } else if speed < 1.75 {
        1.5
    } else {
        2.0
    }
}

fn current_fraction(clip: &ActiveClip) -> f32 {
    let len = clip.shared.buffer.len();
    if len == 0 {
        return 0.0;
    }
    (clip.shared.cursor.load(Ordering::Relaxed) as f32 / len as f32).clamp(0.0, 1.0)
}

fn current_position_ms(clip: &ActiveClip) -> i64 {
    (f64::from(current_fraction(clip)) * clip.duration_ms as f64).round() as i64
}

pub type SharedVoicePlayer = Arc<Mutex<VoicePlayer>>;
