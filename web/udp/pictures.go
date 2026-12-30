package main

import (
	"encoding/binary"
	"math"
	"sync"
	"time"

	"github.com/pion/webrtc/v4"
)

// Pictures, and what programs draw with the browser's graphics card, on the channel "p". It neither sends anything again by itself nor
// keeps an order, and SCTP's own idea of how much a line takes is turned off (it gives up half of its speed for each lost packet, and
// was several times as slow as TCP). In place of that, this does what BBR does for TCP: it finds out how many bytes a second arrive, and
// how long the way is, and sends as much as that and no more.
//
// A message is cut into pieces. With them go others that make up for lost ones: each is the XOR of every so many-th piece, so that one of
// those may be missing without anybody waiting until it was sent again. How many there are depends on how much gets lost. What is still
// missing after that is sent again as soon as the page's answers show it.
//
//	a piece:  u32 its number, a new one also when it is sent again; u32 the message's number; u32 its size; u16 its stream; u16 how many groups
//	          there are, of which each has one piece to make up for a lost one; u16 which piece, those after the message's own being these; u16 0
//	answers:  u32 the last number that came; u16 how long ago, in 0.1 ms; 64 bytes that say which of the 512 before it have come

const (
	pieceHead = 20
	pieceData = 1140
	answered  = 512
	firstRate = 250e3 // bytes a second, until more is known
	leastWait = 5 * time.Millisecond
)

type message struct {
	name    [6]byte // stream and number, as the gateway says them
	data    []byte
	pieces  int
	groups  int
	there   []bool // which pieces have arrived
	missing []int  // of each group: how many more pieces the page needs
	left    int    // groups that miss some
	next    int    // the first piece that has not been sent at all
}

type flying struct {
	number  uint32
	of      *message
	index   int
	size    int
	sent    time.Time
	arrived uint64    // bytes that had arrived when it was sent
	when    time.Time // and when the last of them did
	first   time.Time // when the one that arrived last was sent
	idle    bool      // there was not enough to send
	gone    bool      // it has arrived, or is taken for lost
}

type best struct { // the largest value lately
	now, before float64
	since       time.Time
}

func (b *best) add(v float64, span time.Duration, now time.Time) {
	if now.Sub(b.since) > span {
		b.before, b.now, b.since = b.now, 0, now
	}
	b.now = math.Max(b.now, v)
}
func (b *best) get() float64 { return math.Max(b.now, b.before) }

type pictures struct {
	sync.Mutex
	channel *webrtc.DataChannel
	done    func(name []byte) // the page has it
	gone    func(name []byte) // all of it has been sent once
	wake    chan struct{}
	closed  chan struct{}
	once    sync.Once

	waiting []*message
	again   []*flying
	out     []*flying // by number, the oldest first
	flying  int       // bytes
	number  uint32

	arrived  uint64
	when     time.Time
	first    time.Time
	speed    best // bytes a second
	quickest best // minus seconds there and back
	usual    time.Duration
	lost     float64 // the share of pieces, lately
	heard    time.Time
	tries    int
	free     time.Time // when the next may go

	filling bool // it is not known yet how much the line takes
	full    float64
	rounds  int
	round   time.Time
	phase   int
	turned  time.Time
}

func newPictures(channel *webrtc.DataChannel, gone, done func([]byte)) *pictures {
	now := time.Now()
	p := &pictures{channel: channel, gone: gone, done: done, wake: make(chan struct{}, 1), closed: make(chan struct{}), filling: true, when: now, first: now, heard: now, round: now, turned: now}
	channel.OnMessage(func(m webrtc.DataChannelMessage) { p.answer(m.Data) })
	channel.OnOpen(func() { go p.run() })
	channel.OnClose(p.close)
	return p
}

func (p *pictures) close() { p.once.Do(func() { close(p.closed) }) }

func (p *pictures) nudge() {
	select {
	case p.wake <- struct{}{}:
	default:
	}
}

func (p *pictures) send(body []byte) {
	if len(body) < 7 {
		return
	}
	m := &message{data: body[6:]}
	copy(m.name[:], body)
	m.pieces = (len(m.data) + pieceData - 1) / pieceData
	if m.pieces > 40000 {
		return // the gateway sends it over TCP
	}
	p.Lock()
	if p.lost > 0.001 {
		m.groups = int(math.Ceil(float64(m.pieces) * math.Min(0.34, 0.05+4*p.lost)))
		if p.lost > 0.004 { // losses come in runs: these are to be of different groups
			m.groups = max(m.groups, min(8, (m.pieces+1)/2))
		}
	}
	groups := max(1, m.groups)
	m.there, m.missing, m.left = make([]bool, m.pieces+m.groups), make([]int, groups), groups
	for i := range m.missing {
		m.missing[i] = (m.pieces - i + groups - 1) / groups
	}
	p.waiting = append(p.waiting, m)
	p.Unlock()
	p.nudge()
}

func (p *pictures) way() time.Duration {
	if q := p.quickest.get(); q > -1e8 && q != 0 {
		return time.Duration(-q * 1e9)
	}
	return 200 * time.Millisecond
}

func (p *pictures) rate() float64 { return math.Max(p.speed.get(), firstRate/4) }

// Bytes a second that go now: somewhat more than arrive at times, to see whether the line takes them, and less after that.
func (p *pictures) pace() float64 {
	if p.speed.get() == 0 {
		return firstRate * 2
	}
	if p.filling {
		return p.rate() * 2.5
	}
	if p.usual > p.way()+80*time.Millisecond { // it waits somewhere, and so does what the user does
		return p.rate() * 0.75
	}
	return p.rate() * [...]float64{1.25, 0.8, 1, 1, 1, 1}[p.phase]
}

func (p *pictures) window() int {
	if p.speed.get() == 0 {
		return 64 << 10
	}
	return max(32<<10, int(p.rate()*(2*p.way().Seconds()+0.03)))
}

func (p *pictures) run() {
	timer := time.NewTimer(time.Hour)
	for {
		p.Lock()
		wait := p.go_on(time.Now())
		p.Unlock()
		timer.Reset(wait)
		select {
		case <-p.closed:
			return
		case <-p.wake:
		case <-timer.C:
		}
	}
}

// Sends what may go now. Returns when to look again, at the latest.
func (p *pictures) go_on(now time.Time) time.Duration {
	if span := max(p.way(), 20*time.Millisecond); now.Sub(p.turned) > span {
		p.phase, p.turned = (p.phase+1)%6, now
	}
	patience := max(2*p.usual, 2*p.way()) + 60*time.Millisecond
	if patience <<= min(p.tries, 4); len(p.out) > 0 && now.Sub(p.heard) > patience && now.Sub(p.out[len(p.out)-1].sent) > patience/2 {
		// No answer: the last ones may be lost, or all of them.
		p.tries++
		p.heard = now
		for _, f := range p.out {
			p.drop(f)
		}
		p.out = p.out[:0]
	}
	if p.free.Before(now.Add(-leastWait)) {
		p.free = now.Add(-leastWait)
	}
	for !p.free.After(now) {
		if p.flying >= p.window() || p.channel.BufferedAmount() > 1<<18 {
			return 50 * time.Millisecond // an answer wakes us
		}
		m, index := p.next()
		if m == nil {
			if len(p.out) == 0 {
				return time.Hour
			}
			return 20 * time.Millisecond
		}
		p.put(m, index, now)
	}
	return max(p.free.Sub(now), time.Millisecond)
}

func (p *pictures) next() (*message, int) {
	for len(p.again) > 0 {
		f := p.again[0]
		p.again = p.again[1:]
		if p.needs(f.of, f.index) {
			return f.of, f.index
		}
	}
	for len(p.waiting) > 0 {
		m := p.waiting[0]
		if m.next < m.pieces+m.groups {
			m.next++
			if m.next == m.pieces+m.groups {
				p.waiting = p.waiting[1:]
				p.gone(m.name[:])
			}
			return m, m.next - 1
		}
		p.waiting = p.waiting[1:]
	}
	return nil, 0
}

func (m *message) group(index int) int {
	if index >= m.pieces {
		return index - m.pieces
	}
	return index % max(1, m.groups)
}

func (p *pictures) needs(m *message, index int) bool {
	return !m.there[index] && m.missing[m.group(index)] > 0
}

func (p *pictures) put(m *message, index int, now time.Time) {
	var body []byte
	if index < m.pieces {
		body = m.data[index*pieceData : min(len(m.data), (index+1)*pieceData)]
	} else {
		body = make([]byte, min(pieceData, len(m.data)))
		for i := index - m.pieces; i < m.pieces; i += m.groups {
			for at, b := range m.data[i*pieceData : min(len(m.data), (i+1)*pieceData)] {
				body[at] ^= b
			}
		}
	}
	all := make([]byte, pieceHead+len(body))
	binary.LittleEndian.PutUint32(all, p.number)
	copy(all[4:8], m.name[2:])
	binary.LittleEndian.PutUint32(all[8:], uint32(len(m.data)))
	copy(all[12:14], m.name[:2])
	binary.LittleEndian.PutUint16(all[14:], uint16(m.groups))
	binary.LittleEndian.PutUint16(all[16:], uint16(index))
	copy(all[pieceHead:], body)
	if len(p.out) == 0 { // it was quiet
		p.when, p.first, p.heard = now, now, now
	}
	size := len(all) + 60
	p.out = append(p.out, &flying{number: p.number, of: m, index: index, size: size, sent: now, arrived: p.arrived, when: p.when, first: p.first,
		idle: len(p.waiting) == 0 && len(p.again) == 0})
	p.number++
	p.flying += size
	p.free = p.free.Add(time.Duration(float64(size) / p.pace() * 1e9))
	p.channel.Send(all)
}

// Taken for lost.
func (p *pictures) drop(f *flying) {
	if f.gone {
		return
	}
	f.gone = true
	p.flying -= f.size
	p.lost += (1 - p.lost) / 500
	if p.needs(f.of, f.index) {
		p.again = append(p.again, f)
	}
}

func (p *pictures) answer(body []byte) {
	if len(body) != 6+answered/8 {
		return
	}
	now := time.Now()
	last, ago := binary.LittleEndian.Uint32(body), time.Duration(binary.LittleEndian.Uint16(body[4:]))*100*time.Microsecond
	var finished []*message
	p.Lock()
	var newest *flying
	for _, f := range p.out {
		back := last - f.number
		if f.gone || back > answered || back > 0 && body[6+(back-1)/8]>>((back-1)%8)&1 == 0 {
			continue
		}
		f.gone = true
		p.flying -= f.size
		p.arrived += uint64(f.size)
		p.lost -= p.lost / 500
		newest = f
		if m, g := f.of, f.of.group(f.index); p.needs(m, f.index) {
			m.there[f.index] = true
			if m.missing[g]--; m.missing[g] == 0 {
				if m.left--; m.left == 0 {
					finished = append(finished, m)
				}
			}
		}
	}
	if newest != nil {
		p.heard, p.tries = now, 0
		p.learn(newest, now, ago, newest.number == last)
		// What was sent a while before one that has arrived, and has not, is lost.
		space := max(p.usual/8, 3*time.Millisecond)
		for _, f := range p.out {
			if !f.gone && newest.number-f.number < 1<<31 && newest.number-f.number > 3 && newest.sent.Sub(f.sent) > space {
				p.drop(f)
			}
		}
	}
	keep := p.out[:0]
	for _, f := range p.out {
		if !f.gone {
			keep = append(keep, f)
		}
	}
	clear(p.out[len(keep):])
	p.out = keep
	p.Unlock()
	for _, m := range finished {
		p.done(m.name[:])
	}
	p.nudge()
}

func (p *pictures) learn(f *flying, now time.Time, ago time.Duration, timed bool) {
	if timed {
		took := max(now.Sub(f.sent)-ago, 100*time.Microsecond)
		if p.usual == 0 {
			p.usual = took
		}
		p.usual += (took - p.usual) / 8
		if now.Sub(p.quickest.since) > 10*time.Second {
			p.quickest.before, p.quickest.now, p.quickest.since = p.quickest.now, -1e9, now
			if p.quickest.before == 0 {
				p.quickest.before = -1e9
			}
		}
		p.quickest.now = math.Max(p.quickest.now, -took.Seconds())
	}
	span := max(now.Sub(f.when), f.sent.Sub(f.first)).Seconds()
	p.when, p.first = now, f.sent
	if span < math.Max(0.002, p.way().Seconds()*0.5) {
		return // too short to say anything
	}
	rate := float64(p.arrived-f.arrived) / span
	if !f.idle || rate > p.speed.get() {
		p.speed.add(rate, max(time.Second, 8*p.way()), now)
	}
	if p.filling && !f.idle && now.Sub(p.round) > p.way() {
		p.round = now
		if p.speed.get() > p.full*1.25 {
			p.full, p.rounds = p.speed.get(), 0
		} else if p.rounds++; p.rounds >= 3 {
			p.filling = false
		}
	}
}
