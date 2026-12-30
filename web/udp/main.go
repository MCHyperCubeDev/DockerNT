// pntudp: what the gateway (web/desktop/gateway.py) and a page say to each other over UDP, as WebRTC does it. One lost packet does not
// hold up the others there, as it does on a TCP connection. The gateway starts one for each page that may have it.
//
// Pictures have a way of their own: pictures.go.
// Descriptor 0 has messages from the gateway, and 1 those for it: u32 bytes that follow, little-endian; u8 kind; the rest.
//
//	to us:    't' relays that we may use (JSON, as WebRTC has them), before all else; 'o' the page's offer (SDP); 'c' one of its addresses (JSON); 's' something small; 'a' sound
//	from us:  'o' our answer; 'c' one of our addresses; 's' something small from the page; 'u' it is there, and for how many ms a packet
//	          is under way there and back; 'd' nothing has come for a while; 'r' every second while the connection uses a relay, and once after
//	          that: u64 bytes that went through it, both ways; u8 whether it still does
//
//	with a file: 'p' to us, how many bytes of it may go a second (u64)
//	with WEBNT_UDP_PICTURES: 'P' to us, something large: u16 stream, u32 number, the rest; 'f' and 'k' from us, stream and number of one that has been sent, or has arrived
//
// With a descriptor as its second argument it sends that file, and nothing else: file.go.
//
// On the channel "b" is the time, which the page sends back: so both sides know that the other is there.
package main

import (
	"bufio"
	"encoding/binary"
	"encoding/json"
	"io"
	"os"
	"strconv"
	"strings"
	"sync"
	"time"

	"github.com/pion/ice/v4"
	"github.com/pion/webrtc/v4"
)

const (
	beat    = 250 * time.Millisecond
	silence = 1500 * time.Millisecond // without anything from the page: it cannot be reached
	most    = 1 << 26
)

type out struct {
	sync.Mutex
	to *bufio.Writer
}

func (o *out) say(kind byte, body []byte) {
	o.Lock()
	defer o.Unlock()
	var head [5]byte
	binary.LittleEndian.PutUint32(head[:], uint32(len(body)+1))
	head[4] = kind
	o.to.Write(head[:])
	o.to.Write(body)
	if o.to.Flush() != nil {
		os.Exit(0) // the gateway has gone
	}
}

type side struct {
	peer     *webrtc.PeerConnection
	channels map[byte]*webrtc.DataChannel
	pictures *pictures
	heard    time.Time
	up       bool
	wait     time.Duration
	sync.Mutex
}

func (s *side) close() {
	if s != nil {
		if s.pictures != nil {
			s.pictures.close()
		}
		s.peer.Close()
	}
}

var begin, withPictures = time.Now(), os.Getenv("WEBNT_UDP_PICTURES") != ""

func connect(api *webrtc.API, servers []webrtc.ICEServer, offer string, o *out, file *os.File) (*side, error) {
	config := webrtc.Configuration{ICEServers: servers}
	if os.Getenv("WEBNT_UDP_RELAYED") != "" { // for tests
		config.ICETransportPolicy = webrtc.ICETransportPolicyRelay
	}
	peer, err := api.NewPeerConnection(config)
	if err != nil {
		return nil, err
	}
	s := &side{peer: peer, channels: map[byte]*webrtc.DataChannel{}}
	peer.OnICECandidate(func(c *webrtc.ICECandidate) {
		if c != nil {
			body, _ := json.Marshal(c.ToJSON())
			o.say('c', body)
		}
	})
	yes, no, never := true, false, uint16(0)
	kinds := "sab"
	if file != nil {
		kinds = "f"
	} else if withPictures {
		kinds = "sabp"
	}
	for i, kind := range []byte(kinds) {
		id := uint16(i)
		options := &webrtc.DataChannelInit{Negotiated: &yes, ID: &id, Ordered: &no}
		if kind == 'f' {
			options.Ordered = &yes
		}
		if kind == 'a' || kind == 'b' || kind == 'p' {
			options.MaxRetransmits = &never
		}
		channel, err := peer.CreateDataChannel(string(kind), options)
		if err != nil {
			peer.Close()
			return nil, err
		}
		s.channels[kind] = channel
	}
	if file != nil {
		sendFile(file, s.channels['f'], func() {
			s.Lock()
			s.heard, s.up = time.Now(), true
			s.Unlock()
		})
	} else {
		s.listen(o)
		if withPictures {
			s.pictures = newPictures(s.channels['p'], func(name []byte) { o.say('f', name) }, func(name []byte) { o.say('k', name) })
		}
	}
	if err = peer.SetRemoteDescription(webrtc.SessionDescription{Type: webrtc.SDPTypeOffer, SDP: offer}); err == nil {
		var answer webrtc.SessionDescription
		if answer, err = peer.CreateAnswer(nil); err == nil {
			o.say('o', []byte(answer.SDP)) // before the addresses, which come from here on
			err = peer.SetLocalDescription(answer)
		}
	}
	if err != nil {
		peer.Close()
		return nil, err
	}
	go s.watch(o)
	return s, nil
}

// What comes from the page.
func (s *side) listen(o *out) {
	s.channels['s'].OnMessage(func(m webrtc.DataChannelMessage) {
		s.Lock()
		s.heard = time.Now()
		s.Unlock()
		o.say('s', m.Data)
	})
	s.channels['b'].OnMessage(func(m webrtc.DataChannelMessage) {
		if len(m.Data) != 8 {
			return
		}
		now := time.Now()
		took := now.Sub(begin) - time.Duration(binary.LittleEndian.Uint64(m.Data))
		s.Lock()
		if s.wait == 0 || took < s.wait {
			s.wait = took
		} else {
			s.wait += (took - s.wait) / 16
		}
		s.heard, s.up = now, true
		wait := s.wait
		s.Unlock()
		o.say('u', []byte(strconv.FormatFloat(wait.Seconds()*1000, 'f', 1, 64)))
	})
}

// Says how things are, as long as there is a connection.
func (s *side) watch(o *out) {
	counted, relayed := uint64(0), false
	for n := 1; ; n++ {
		time.Sleep(beat)
		if s.peer.ConnectionState() == webrtc.PeerConnectionStateClosed {
			return
		}
		s.Lock()
		lost := s.up && time.Since(s.heard) > silence
		if lost {
			s.up = false
		}
		s.Unlock()
		if lost {
			o.say('d', nil)
		}
		if n%4 == 0 {
			ice := s.peer.SCTP().Transport().ICETransport()
			all := total(s.peer)
			pair, _ := ice.GetSelectedCandidatePair()
			through := pair != nil && pair.Local != nil && pair.Local.Typ == webrtc.ICECandidateTypeRelay
			if through || relayed { // what went before it was noticed counts as well
				still := byte(0)
				if through {
					still = 1
				}
				o.say('r', append(binary.LittleEndian.AppendUint64(nil, all-counted), still))
			}
			counted, relayed = all, through
		}
		// Not onto what waits already: they would all come at once later.
		if channel := s.channels['b']; channel != nil && channel.ReadyState() == webrtc.DataChannelStateOpen && channel.BufferedAmount() < 1<<16 {
			channel.Send(binary.LittleEndian.AppendUint64(nil, uint64(time.Since(begin))))
		}
	}
}

// Bytes that went either way so far, with what each packet needs around it.
func total(peer *webrtc.PeerConnection) (all uint64) {
	const around = 28 + 36 // IP and UDP, and what the relay adds
	for _, one := range peer.GetStats() {
		if t, ok := one.(webrtc.TransportStats); ok {
			bytes := t.BytesSent + t.BytesReceived
			all += bytes + bytes/1000*around
		}
	}
	return all
}

func (s *side) send(kind byte, body []byte) {
	channel := s.channels[kind]
	if channel == nil || channel.ReadyState() != webrtc.DataChannelStateOpen {
		return
	}
	if channel.BufferedAmount() < 1<<16 { // the same goes over TCP
		channel.Send(body)
	}
}

func main() {
	settings := webrtc.SettingEngine{}
	settings.SetICEMulticastDNSMode(ice.MulticastDNSModeDisabled)
	settings.SetICETimeouts(5*time.Second, 20*time.Second, time.Second)
	settings.SetSCTPRTOMax(time.Second)
	settings.SetSCTPMaxReceiveBufferSize(1 << 20)
	if withPictures {
		settings.SetSCTPMinCwnd(1 << 24)
	}
	settings.SetIncludeLoopbackCandidate(os.Getenv("WEBNT_UDP_LOOPBACK") != "") // for tests
	api := webrtc.NewAPI(webrtc.WithSettingEngine(settings))
	var servers, relays []webrtc.ICEServer
	if len(os.Args) > 1 && os.Args[1] != "" {
		for _, one := range strings.Split(os.Args[1], ",") {
			servers = append(servers, webrtc.ICEServer{URLs: []string{"stun:" + one}})
		}
	}
	var file *os.File
	if len(os.Args) > 2 {
		number, err := strconv.Atoi(os.Args[2])
		if err != nil || number < 3 {
			os.Exit(2)
		}
		file = os.NewFile(uintptr(number), "file")
		rate.Store(1 << 20)
	}
	o, in := &out{to: bufio.NewWriterSize(os.Stdout, 1<<16)}, bufio.NewReaderSize(os.Stdin, 1<<16)
	var s *side
	var early []webrtc.ICECandidateInit
	for {
		var head [5]byte
		if _, err := io.ReadFull(in, head[:]); err != nil {
			return
		}
		size, kind := binary.LittleEndian.Uint32(head[:]), head[4]
		if size < 1 || size > most {
			return
		}
		body := make([]byte, size-1)
		if _, err := io.ReadFull(in, body); err != nil {
			return
		}
		switch kind {
		case 't':
			if json.Unmarshal(body, &relays) != nil {
				relays = nil
			}
		case 'o': // also when the page tries again
			s.close()
			s = nil
			made, err := connect(api, append(append([]webrtc.ICEServer{}, servers...), relays...), string(body), o, file)
			if err != nil {
				os.Stderr.WriteString("pntudp: " + err.Error() + "\n")
				early = nil
				continue
			}
			s = made
			for _, one := range early {
				made.peer.AddICECandidate(one)
			}
			early = nil
		case 'c':
			var one webrtc.ICECandidateInit
			if json.Unmarshal(body, &one) != nil {
				continue
			}
			if s != nil {
				s.peer.AddICECandidate(one)
			} else if len(early) < 50 {
				early = append(early, one)
			}
		case 'p':
			if len(body) == 8 {
				rate.Store(binary.LittleEndian.Uint64(body))
			}
		case 'P':
			if s != nil && s.pictures != nil {
				s.pictures.send(body)
			}
		case 's', 'a':
			if s != nil {
				s.send(kind, body)
			}
		}
	}
}
