//! Which tiles stay in memory, in Rust. residency.cpp does the same step by step.
//! Only the last part of this file, the boundary to C, is unsafe.
#![deny(unsafe_op_in_unsafe_fn)]

use std::cmp::Reverse;
use std::collections::BinaryHeap;
use std::mem::MaybeUninit;

const PLACE_BITS: u32 = 24;
const PLACE_MASK: u32 = (1 << PLACE_BITS) - 1;
const LAST_FRAME: u64 = (1 << 31) - 1;
/// A wanted tile gives way only to one that counts this much more. Else two
/// tiles of about the same rank would take turns.
const CLEARLY: f32 = 1.25;

// ---- The types of residency.h

#[repr(C)]
#[derive(Clone, Copy, Default)]
pub struct Handle {
    place: u32,
    version: u32,
}

#[repr(C)]
pub struct Setup {
    entries: u32,
    number: u32,
    video: u64,
    system: u64,
    first: u32,
}

const SHOWN: u32 = 1;
const ROOT: u32 = 2;

#[repr(C)]
pub struct Want {
    key: u64,
    at: Handle,
    parent: Handle,
    rank: f32,
    size: u32,
    flags: u32,
    state: u32,
}

#[repr(u32)]
#[derive(Clone, Copy)]
enum What {
    Make,
    Send,
    Leave,
    Forget,
}

#[repr(C)]
pub struct Order {
    key: u64,
    at: Handle,
    what: u32,
    size: u32,
}

#[repr(C)]
pub struct Totals {
    video: u64,
    system: u64,
    leaving: u64,
    entries: u32,
    making: u32,
}

// ---- The table

#[repr(u8)]
#[derive(Clone, Copy, PartialEq)]
enum State {
    Free,
    Asked, // from here to Video as in the header
    Making,
    System,
    Leaving,
    Video,
    Gone, // dropped, but a frame may still read its place in video memory
}

#[derive(Clone)]
struct Entry {
    key: u64,
    parent: Handle,
    version: u32,
    used: u32, // the last frame that asked for it
    rank: f32,
    size: u32,
    state: State,
    held: bool, // in the frame `used`, as a parent of what is shown
    root: bool,
}
const _: () = assert!(size_of::<Entry>() == 40);

/// Entries in the order in which they are served or have to go.
#[derive(Clone, Copy, PartialEq, Eq, PartialOrd, Ord)]
struct Turn {
    order: u64,
    place: u32,
}

/// A place in video memory that is read until this frame is done.
#[derive(Clone, Copy, Default)]
struct Left {
    place: u32,
    version: u32,
    frame: u32,
}

/// The orders of one call of plan, in the memory of the caller.
struct Orders<'a> {
    to: &'a mut [MaybeUninit<Order>],
    given: usize,
}

impl Orders<'_> {
    fn give(&mut self, key: u64, at: Handle, what: What, size: u32) {
        self.to[self.given].write(Order { key, at, what: what as u32, size });
        self.given += 1;
    }
    /// Whether it holds what one tile can need: two orders to drop another, and its own.
    fn full(&self) -> bool {
        self.given + 3 > self.to.len()
    }
}

#[derive(PartialEq)]
enum Room {
    Now,
    Later,
    No,
}

pub struct Table {
    number: u32,
    now: u32,
    done: u32,
    video_most: u64,
    system_most: u64,
    video: u64,
    system: u64,
    leaving: u64,
    claimed: u64,
    making: u32,
    missing: u32,
    worn: u32,
    entries: Box<[Entry]>,
    slots: Box<[Option<Place>]>,
    free: Vec<u32>,
    askers: Vec<u32>,
    asking: Vec<Turn>,
    video_turns: BinaryHeap<Reverse<Turn>>,
    system_turns: BinaryHeap<Reverse<Turn>>,
    video_listed: bool,
    system_listed: bool,
    left: Box<[Left]>, // a ring, by frame
    left_first: usize,
    left_count: usize,
}

/// The index of an entry, plus 1, in the hash table. So an empty slot is 0 and
/// takes no more room than a full one.
type Place = std::num::NonZeroU32;

fn sane(rank: f32) -> f32 {
    if rank > 0. { rank.min(f32::MAX) } else { 0. } // 0 for what is no number
}

impl Table {
    fn new(s: &Setup) -> Table {
        let n = s.entries as usize;
        let empty = Entry {
            key: 0,
            parent: Handle::default(),
            version: if s.first != 0 { s.first } else { 1 },
            used: 0,
            rank: 0.,
            size: 0,
            state: State::Free,
            held: false,
            root: false,
        };
        Table {
            number: s.number,
            now: 0,
            done: 0,
            video_most: s.video,
            system_most: s.system,
            video: 0,
            system: 0,
            leaving: 0,
            claimed: 0,
            making: 0,
            missing: 0,
            worn: 0,
            entries: vec![empty; n].into(),
            slots: vec![None; (2 * n).next_power_of_two().max(4)].into(),
            free: (0..s.entries).rev().collect(),
            askers: Vec::with_capacity(n),
            asking: Vec::with_capacity(n),
            video_turns: BinaryHeap::with_capacity(n),
            system_turns: BinaryHeap::with_capacity(n),
            video_listed: false,
            system_listed: false,
            left: vec![Left::default(); n].into(),
            left_first: 0,
            left_count: 0,
        }
    }

    fn begin(&mut self, now: u64, done: u64) -> bool {
        if now <= self.now.into() || now > LAST_FRAME || done < self.done.into() || done >= now {
            return false;
        }
        (self.now, self.done) = (now as u32, done as u32);
        self.askers.clear();
        self.missing = 0;
        true
    }

    fn want(&mut self, wants: &mut [Want]) -> u32 {
        let mut lost = 0;
        for w in wants {
            let known = self.place_of(w.at).filter(|&i| self.entries[i].key == w.key);
            let Some(i) = known.or_else(|| self.find(w.key)).or_else(|| self.add(w.key, w.size)) else {
                (w.at, w.state) = (Handle::default(), 0);
                lost += 1;
                continue;
            };
            self.touch(i);
            let e = &mut self.entries[i];
            e.rank = e.rank.max(sane(w.rank));
            e.parent = w.parent;
            e.root |= w.flags & ROOT != 0;
            w.state = e.state as u32;
            w.at = self.handle(i);
            if w.flags & SHOWN != 0 {
                self.hold(w.parent);
            }
        }
        self.missing += lost;
        lost
    }

    fn plan(&mut self, mut sends: u32, makes: u32, to: &mut [MaybeUninit<Order>]) -> u32 {
        let mut orders = Orders { to, given: 0 };
        let out = &mut orders;
        self.release(out);
        self.asking.clear();
        for &i in &self.askers {
            self.asking.push(Turn { order: !u64::from(self.entries[i as usize].rank.to_bits()), place: i });
        }
        self.asking.sort_unstable();
        (self.video_listed, self.system_listed) = (false, false);
        self.claimed = 0;
        while self.free.len() < self.missing as usize && self.drop_oldest(0., out) {} // only what nobody wants
        while self.system > self.system_most && self.drop_oldest(f32::MAX, out) {}
        for k in 0..self.asking.len() {
            if out.full() {
                break;
            }
            let i = self.asking[k].place as usize;
            let Entry { state, used, size, rank, key, .. } = self.entries[i];
            if used != self.now {
                continue;
            }
            if state == State::Asked && self.making < makes {
                if !self.system_room(size, rank, out) {
                    continue;
                }
                self.entries[i].state = State::Making;
                self.making += 1;
                self.system += u64::from(size);
                out.give(key, self.handle(i), What::Make, size);
            } else if state == State::System && sends > 0 {
                if self.video_room(size, rank, out) != Room::Now {
                    continue;
                }
                self.entries[i].state = State::Video;
                sends -= 1;
                self.video += u64::from(size);
                out.give(key, self.handle(i), What::Send, size);
            }
        }
        out.given as u32
    }

    fn made(&mut self, at: Handle, size: u32) -> bool {
        let Some(i) = self.place_of(at).filter(|&i| self.entries[i].state == State::Making) else {
            return false;
        };
        let e = &mut self.entries[i];
        self.making -= 1;
        self.system = self.system + u64::from(size) - u64::from(e.size);
        (e.size, e.state) = (size, State::System);
        true
    }

    fn invalidate(&mut self, at: Handle) -> bool {
        let Some(i) = self.place_of(at) else { return false };
        // Commands of this frame may be recorded already, so it counts as a reader.
        if self.entries[i].state == State::Video {
            self.leave(i, self.now);
        }
        self.forget(i);
        true
    }

    fn state_of(&self, at: Handle) -> u32 {
        self.place_of(at).map_or(0, |i| self.entries[i].state as u32)
    }

    fn totals(&self) -> Totals {
        Totals {
            video: self.video,
            system: self.system,
            leaving: self.leaving,
            entries: (self.entries.len() - self.free.len()) as u32 - self.worn,
            making: self.making,
        }
    }

    fn handle(&self, i: usize) -> Handle {
        Handle { place: self.number << PLACE_BITS | i as u32, version: self.entries[i].version }
    }

    /// The entry that a handle names, or none if it is out of date.
    fn place_of(&self, at: Handle) -> Option<usize> {
        let i = (at.place & PLACE_MASK) as usize;
        if at.version == 0 || at.place >> PLACE_BITS != self.number {
            return None;
        }
        let e = self.entries.get(i)?;
        (e.version == at.version && e.state != State::Free && e.state != State::Gone).then_some(i)
    }

    // ---- Keys, in a hash table with open addresses

    fn slot_for(&self, key: u64) -> usize {
        let key = (key ^ key >> 30).wrapping_mul(0xbf58476d1ce4e5b9);
        let key = (key ^ key >> 27).wrapping_mul(0x94d049bb133111eb);
        (key ^ key >> 31) as usize & (self.slots.len() - 1)
    }
    fn next(&self, slot: usize) -> usize {
        (slot + 1) & (self.slots.len() - 1)
    }
    fn listed(&self, slot: usize) -> Option<usize> {
        self.slots[slot].map(|p| p.get() as usize - 1)
    }
    fn find(&self, key: u64) -> Option<usize> {
        let mut s = self.slot_for(key);
        while let Some(i) = self.listed(s) {
            if self.entries[i].key == key {
                return Some(i);
            }
            s = self.next(s);
        }
        None
    }
    fn add(&mut self, key: u64, size: u32) -> Option<usize> {
        let place = self.free.pop()?;
        let i = place as usize;
        let e = &mut self.entries[i];
        (e.key, e.size, e.used, e.state, e.root) = (key, size, 0, State::Asked, false);
        let mut s = self.slot_for(key);
        while self.slots[s].is_some() {
            s = self.next(s);
        }
        self.slots[s] = Place::new(place + 1);
        Some(i)
    }
    fn unlist(&mut self, i: usize) {
        let mut hole = self.slot_for(self.entries[i].key);
        while self.listed(hole) != Some(i) {
            hole = self.next(hole);
        }
        // Those behind it move up, unless they would come before their place.
        let mask = self.slots.len() - 1;
        let mut s = self.next(hole);
        while let Some(other) = self.listed(s) {
            let home = self.slot_for(self.entries[other].key);
            if s.wrapping_sub(home) & mask >= s.wrapping_sub(hole) & mask {
                self.slots[hole] = self.slots[s];
                hole = s;
            }
            s = self.next(s);
        }
        self.slots[hole] = None;
    }

    // ---- What a frame asks for

    fn touch(&mut self, i: usize) {
        let e = &mut self.entries[i];
        if e.used == self.now {
            return;
        }
        (e.used, e.rank, e.held) = (self.now, 0., false);
        if matches!(e.state, State::Asked | State::System) && self.askers.len() < self.entries.len() {
            self.askers.push(i as u32);
        }
    }
    fn hold(&mut self, mut at: Handle) {
        while let Some(i) = self.place_of(at) {
            self.touch(i);
            let e = &mut self.entries[i];
            if e.held {
                return;
            }
            e.held = true;
            at = e.parent;
        }
    }

    // ---- What has to go

    /// The place in video memory is free once the card is done with `frame`.
    fn leave(&mut self, i: usize, frame: u32) {
        let e = &mut self.entries[i];
        self.leaving += u64::from(e.size);
        e.state = State::Leaving;
        let end = (self.left_first + self.left_count) % self.left.len();
        self.left[end] = Left { place: i as u32, version: e.version, frame };
        self.left_count += 1;
    }
    fn release(&mut self, out: &mut Orders) {
        while self.left_count > 0 && out.given < out.to.len() {
            let Left { place, version, frame } = self.left[self.left_first];
            if frame > self.done {
                break;
            }
            self.left_first = (self.left_first + 1) % self.left.len();
            self.left_count -= 1;
            let i = place as usize;
            let e = &mut self.entries[i];
            self.leaving -= u64::from(e.size);
            self.video -= u64::from(e.size);
            out.give(e.key, Handle { place: self.number << PLACE_BITS | place, version }, What::Leave, e.size);
            if e.state == State::Gone {
                self.free_entry(i);
            } else {
                e.state = State::System;
            }
        }
    }
    /// Drops the copy in system memory, or stops the making. Old handles are out
    /// of date from now on.
    fn forget(&mut self, i: usize) {
        self.unlist(i);
        let e = &mut self.entries[i];
        if e.state != State::Asked {
            self.system -= u64::from(e.size);
        }
        if e.state == State::Making {
            self.making -= 1;
        }
        let read = e.state == State::Leaving;
        e.version = e.version.wrapping_add(1);
        e.state = State::Gone;
        if !read {
            self.free_entry(i);
        }
    }
    fn free_entry(&mut self, i: usize) {
        let e = &mut self.entries[i];
        e.state = State::Free;
        // After the last version an entry is never used again.
        if e.version != 0 {
            self.free.push(i as u32);
        } else {
            self.worn += 1;
        }
    }

    /// Lists what may go. Tiles that nobody wants come first, those out of use for
    /// longest before the others. Then those that are wanted, by rank.
    fn list(&mut self, in_video: bool) {
        let turns = if in_video { &mut self.video_turns } else { &mut self.system_turns };
        let mut list = std::mem::take(turns).into_vec();
        list.clear();
        for (i, e) in self.entries.iter().enumerate() {
            let wanted = e.used == self.now;
            if e.root || (wanted && e.held) {
                continue;
            }
            let there = match e.state {
                State::Video => true,
                State::Free | State::Gone => false,
                State::Asked => !in_video && !wanted,
                _ => !in_video,
            };
            if there {
                let first = if wanted { 1 << 63 } else { u64::from(e.used) << 32 };
                list.push(Reverse(Turn { order: first | u64::from(e.rank.to_bits()), place: i as u32 }));
            }
        }
        *turns = list.into(); // in place
    }
    /// The next one to go, if a tile of this rank may take its room.
    fn pop(&mut self, in_video: bool, rank: f32) -> Option<usize> {
        let turns = if in_video { &mut self.video_turns } else { &mut self.system_turns };
        let i = turns.peek()?.0.place as usize;
        let e = &self.entries[i];
        if e.used == self.now && rank <= e.rank * CLEARLY {
            return None;
        }
        turns.pop();
        Some(i)
    }

    fn video_room(&mut self, size: u32, rank: f32, out: &mut Orders) -> Room {
        let size = u64::from(size);
        while self.video - self.leaving + self.claimed + size > self.video_most {
            if !self.video_listed {
                self.list(true);
                self.video_listed = true;
            }
            if out.full() {
                return Room::No;
            }
            let Some(i) = self.pop(true, rank) else { return Room::No };
            // It may have been dropped as a whole in the meantime.
            if self.entries[i].state == State::Video {
                self.drop_video(i, out);
            }
        }
        if self.video + self.claimed + size <= self.video_most {
            return Room::Now;
        }
        self.claimed += size; // so that no tile of lower rank takes what it waits for
        Room::Later
    }
    fn drop_video(&mut self, i: usize, out: &mut Orders) {
        let at = self.handle(i);
        let e = &mut self.entries[i];
        if e.used > self.done {
            let frame = e.used;
            return self.leave(i, frame);
        }
        self.video -= u64::from(e.size);
        e.state = State::System;
        out.give(e.key, at, What::Leave, e.size);
    }
    fn system_room(&mut self, size: u32, rank: f32, out: &mut Orders) -> bool {
        while self.system + u64::from(size) > self.system_most {
            if !self.drop_oldest(rank, out) {
                return false;
            }
        }
        true
    }
    /// Drops one tile from both memories. This one has to be made again.
    fn drop_oldest(&mut self, rank: f32, out: &mut Orders) -> bool {
        if !self.system_listed {
            self.list(false);
            self.system_listed = true;
        }
        if out.full() {
            return false;
        }
        let Some(i) = self.pop(false, rank) else { return false };
        if self.entries[i].state == State::Video {
            self.drop_video(i, out);
        }
        out.give(self.entries[i].key, self.handle(i), What::Forget, self.entries[i].size);
        self.forget(i);
        true
    }
}

// ---- The boundary to C. A panic ends the program here and never reaches C.
//
// The compiler cannot see what C passes. Each function relies on what
// residency.h asks of the caller: a table comes from create and is not yet
// destroyed, no other thread uses it meanwhile, and an array holds as many
// elements as the call says.

#[repr(C)]
pub struct Api {
    create: unsafe extern "C" fn(*const Setup) -> *mut Table,
    destroy: unsafe extern "C" fn(*mut Table),
    begin: unsafe extern "C" fn(*mut Table, u64, u64) -> u32,
    want: unsafe extern "C" fn(*mut Table, *mut Want, u32) -> u32,
    plan: unsafe extern "C" fn(*mut Table, u32, u32, *mut Order, u32) -> u32,
    made: unsafe extern "C" fn(*mut Table, Handle, u32) -> u32,
    invalidate: unsafe extern "C" fn(*mut Table, Handle) -> u32,
    state: unsafe extern "C" fn(*const Table, Handle) -> u32,
    totals: unsafe extern "C" fn(*const Table) -> Totals,
}

unsafe extern "C" fn create(setup: *const Setup) -> *mut Table {
    // SAFETY: null, or a setup that nobody changes during the call.
    match unsafe { setup.as_ref() } {
        Some(s) if s.entries > 0 && s.entries <= PLACE_MASK && s.number < 256 => Box::into_raw(Box::new(Table::new(s))),
        _ => std::ptr::null_mut(),
    }
}
unsafe extern "C" fn destroy(table: *mut Table) {
    if !table.is_null() {
        // SAFETY: the table comes from Box::into_raw in create, and C gives it back once.
        drop(unsafe { Box::from_raw(table) });
    }
}
unsafe extern "C" fn begin(table: *mut Table, now: u64, done: u64) -> u32 {
    // SAFETY: a table of create that no other thread uses.
    unsafe { &mut *table }.begin(now, done).into()
}
unsafe extern "C" fn want(table: *mut Table, wants: *mut Want, count: u32) -> u32 {
    if count == 0 {
        return 0; // the array may be null then
    }
    // SAFETY: as begin, and `wants` holds `count` elements that are not part of the table.
    unsafe { (*table).want(std::slice::from_raw_parts_mut(wants, count as usize)) }
}
unsafe extern "C" fn plan(table: *mut Table, sends: u32, makes: u32, orders: *mut Order, room: u32) -> u32 {
    if room == 0 {
        return 0;
    }
    // SAFETY: as want. Nothing needs to have been written to the orders yet.
    unsafe { (*table).plan(sends, makes, std::slice::from_raw_parts_mut(orders.cast(), room as usize)) }
}
unsafe extern "C" fn made(table: *mut Table, at: Handle, size: u32) -> u32 {
    // SAFETY: as begin.
    unsafe { &mut *table }.made(at, size).into()
}
unsafe extern "C" fn invalidate(table: *mut Table, at: Handle) -> u32 {
    // SAFETY: as begin.
    unsafe { &mut *table }.invalidate(at).into()
}
unsafe extern "C" fn state(table: *const Table, at: Handle) -> u32 {
    // SAFETY: as begin. This only reads.
    unsafe { &*table }.state_of(at)
}
unsafe extern "C" fn totals(table: *const Table) -> Totals {
    // SAFETY: as begin. This only reads.
    unsafe { &*table }.totals()
}

static API: Api = Api { create, destroy, begin, want, plan, made, invalidate, state, totals };

// SAFETY: no other symbol of the program has this name.
#[unsafe(no_mangle)]
pub extern "C" fn residency_rust() -> &'static Api {
    &API
}
