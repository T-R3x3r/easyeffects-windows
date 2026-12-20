// SPDX-License-Identifier: GPL-3.0-or-later
//! Windows LADSPA adapter for HushMic's portable DPDFNet engine.
//! This keeps model loading and ONNX inference off the WASAPI thread.
use hushmic_denoiser::{init_runtime, Denoiser, Mode, HOP, SAMPLE_RATE};
use ladspa::{DefaultValue, Plugin, PluginDescriptor, Port, PortConnection, PortDescriptor};
use rtrb::{Consumer, Producer, RingBuffer};
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::Arc;
use std::thread::{self, JoinHandle};
use std::time::Duration;

const MODEL: &[u8] = include_bytes!("../../../build/vendor/dpdfnet8_48khz_hr.onnx");
// Three extra 10 ms hops, including the input accumulator. With the model's
// five-hop algorithmic latency this matches the host's 3840-frame latency.
const LEAD: u64 = 3;

struct Job {
    index: u64,
    audio: [f32; HOP],
    db: f32,
    mode: Mode,
}

struct Filter {
    tx: Producer<Job>,
    rx: Consumer<(u64, [f32; HOP])>,
    stopping: Arc<AtomicBool>,
    worker: Option<JoinHandle<()>>,
    input: [f32; HOP],
    output: [f32; HOP],
    cursor: usize,
    index: u64,
}

impl Drop for Filter {
    fn drop(&mut self) {
        self.stopping.store(true, Ordering::Release);
        if let Some(worker) = self.worker.take() {
            worker.thread().unpark();
            let _ = worker.join();
        }
    }
}

fn new_instance(_: &PluginDescriptor, rate: u64) -> Box<dyn Plugin + Send> {
    assert_eq!(rate, SAMPLE_RATE as u64);
    let dll = std::env::current_exe()
        .expect("Executable directory")
        .with_file_name("onnxruntime.dll");
    init_runtime(dll).expect("Load the bundled ONNX Runtime");
    let mut model = Denoiser::from_memory(MODEL).expect("Load DPDFNet8");
    let (tx, mut jobs) = RingBuffer::<Job>::new(6);
    let (mut results, rx) = RingBuffer::new(6);
    let stopping = Arc::new(AtomicBool::new(false));
    let stop = stopping.clone();
    let worker = thread::Builder::new()
        .name("DPDFNet".into())
        .spawn(move || {
            while !stop.load(Ordering::Acquire) {
                if let Ok(job) = jobs.pop() {
                    let mut audio = [0.0; HOP];
                    model.set_mode(job.mode);
                    model.set_attenuation_limit_db(job.db);
                    if model.process_hop(&job.audio, &mut audio).is_err() {
                        audio.fill(0.0);
                    }
                    let _ = results.push((job.index, audio));
                } else {
                    thread::park_timeout(Duration::from_millis(5));
                }
            }
        })
        .expect("Start DPDFNet worker");
    Box::new(Filter {
        tx,
        rx,
        stopping,
        worker: Some(worker),
        input: [0.0; HOP],
        output: [0.0; HOP],
        cursor: 0,
        index: 0,
    })
}

impl Plugin for Filter {
    fn run<'a>(&mut self, count: usize, ports: &[&'a PortConnection<'a>]) {
        let input = ports[0].unwrap_audio();
        let mut output = ports[1].unwrap_audio_mut();
        let db = *ports[2].unwrap_control();
        let mode = match *ports[3].unwrap_control() as i32 {
            1 => Mode::Bypass,
            2 => Mode::Mute,
            _ => Mode::Process,
        };
        for i in 0..count {
            self.input[self.cursor] = input[i];
            output[i] = self.output[self.cursor];
            self.cursor += 1;
            if self.cursor != HOP {
                continue;
            }
            self.cursor = 0;
            let _ = self.tx.push(Job {
                index: self.index,
                audio: self.input,
                db,
                mode,
            });
            if let Some(worker) = self.worker.as_ref() {
                worker.thread().unpark();
            }
            self.index += 1;
            self.output.fill(0.0);
            // Never play a stale hop after a CPU stall. Recover on the next
            // on-time result, with no accumulation of extra delay.
            while let Ok((index, _)) = self.rx.peek() {
                if *index + LEAD > self.index {
                    break;
                }
                if let Ok((index, data)) = self.rx.pop() {
                    if index + LEAD == self.index {
                        self.output = data;
                    }
                }
            }
        }
    }
}

#[allow(improper_ctypes_definitions)]
#[no_mangle]
pub extern "C" fn get_ladspa_descriptor(index: u64) -> Option<PluginDescriptor> {
    if index != 0 {
        return None;
    }
    let audio = |name, desc| Port {
        name,
        desc,
        hint: None,
        default: None,
        lower_bound: None,
        upper_bound: None,
    };
    Some(PluginDescriptor {
        unique_id: 0x45454450,
        label: "dpdfnet_mono",
        properties: ladspa::PROP_NONE,
        name: "DPDFNet8 for Easy Effects (mono)",
        maker: "Easy Effects Windows port, using HushMic and Ceva DPDFNet",
        copyright: "GPL-3.0-or-later",
        new: new_instance,
        ports: vec![
            audio("Input", PortDescriptor::AudioInput),
            audio("Output", PortDescriptor::AudioOutput),
            Port {
                name: "Attenuation Limit (dB)",
                desc: PortDescriptor::ControlInput,
                hint: None,
                default: Some(DefaultValue::Maximum),
                lower_bound: Some(0.0),
                upper_bound: Some(100.0),
            },
            Port {
                name: "Mode",
                desc: PortDescriptor::ControlInput,
                hint: Some(ladspa::HINT_INTEGER),
                default: Some(DefaultValue::Minimum),
                lower_bound: Some(0.0),
                upper_bound: Some(2.0),
            },
        ],
    })
}
