// pntudp: what the gateway (web/desktop/gateway.py) and a page say to each other over UDP, as WebRTC does it. One lost packet does not
// hold up the others there, as it does on a TCP connection. The gateway starts one for each page that may have it.
//
// There are two connections, so that nothing small waits behind pictures: 0 for what is small, with the sound, and 1 for pictures.
// Descriptor 0 has messages from the gateway, and 1 those for it: u32 bytes that follow, little-endian; u8 connection; u8 kind; the rest.
//
//	to us:    't' relays that we may use (JSON, as WebRTC has them), before all else; 'o' the page's offer (SDP); 'c' one of its addresses (JSON); 's' something small; 'a' sound; 'p' a picture: u32 number, bytes
//	from us:  'o' our answer; 'c' one of our addresses; 's' something small from the page; 'u' it is there, and for how many ms a packet
//	          is under way there and back; 'd' nothing has come for a while; 'r' every second while the connection uses a relay, and once after
//	          that: u64 bytes that went through it, both ways; u8 whether it still does
//
// On the way pictures are in pieces: u32 number, u32 bytes of all of it, u32 where this begins. On the channel "b" is the
// time, which the page sends back: so both sides know that the other is there.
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
	piece   = 16 << 10
	beat    = 250 * time.Millisecond
	silence = 1500 * time.Millisecond // without anything from the page: it cannot be reached
	least   = 384 << 10               // bytes that may always be on the way: how fast it goes is the gateway's business (Line)
	most    = 64 << 20
)

type out struct {
	sync.Mutex
	to *bufio.Writer
}

func (o *out) say(side, kind byte, body []byte) {
	o.Lock()
	defer o.Unlock()
	var head [6]byte
	binary.LittleEndian.PutUint32(head[:], uint32(len(body)+2))
	head[4], head[5] = side, kind
	o.to.Write(head[:])
	o.to.Write(body)
	if o.to.Flush() != nil {
		os.Exit(0) // the gateway has gone
	}
}

type side struct {
	number   byte
	peer     *webrtc.PeerConnection
	channels map[byte]*webrtc.DataChannel
	heard    time.Time
	up       bool
	wait     time.Duration
	sync.Mutex
}

func (s *side) close() {
	if s != nil {
		s.peer.Close()
	}
}

var begin = time.Now()

func connect(api *webrtc.API, servers []webrtc.ICEServer, number byte, offer string, o *out) (*side, error) {
	config := webrtc.Configuration{ICEServers: servers}
	if os.Getenv("WEBNT_UDP_RELAYED") != "" { // for tests
		config.ICETransportPolicy = webrtc.ICETransportPolicyRelay
	}
	peer, err := api.NewPeerConnection(config)
	if err != nil {
		return nil, err
	}
	s := &side{number: number, peer: peer, channels: map[byte]*webrtc.DataChannel{}}
	peer.OnICECandidate(func(c *webrtc.ICECandidate) {
		if c != nil {
			body, _ := json.Marshal(c.ToJSON())
			o.say(number, 'c', body)
		}
	})
	yes, no, never := true, false, uint16(0)
	for i, kind := range []byte("sapb") {
		id := uint16(i)
		options := &webrtc.DataChannelInit{Negotiated: &yes, ID: &id, Ordered: &no}
		if kind == 'a' || kind == 'b' {
			options.MaxRetransmits = &never
		}
		channel, err := peer.CreateDataChannel(string(kind), options)
		if err != nil {
			peer.Close()
			return nil, err
		}
		s.channels[kind] = channel
	}
	s.channels['s'].OnMessage(func(m webrtc.DataChannelMessage) {
		s.Lock()
		s.heard = time.Now()
		s.Unlock()
		o.say(number, 's', m.Data)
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
		o.say(number, 'u', []byte(strconv.FormatFloat(wait.Seconds()*1000, 'f', 1, 64)))
	})
	if err = peer.SetRemoteDescription(webrtc.SessionDescription{Type: webrtc.SDPTypeOffer, SDP: offer}); err == nil {
		var answer webrtc.SessionDescription
		if answer, err = peer.CreateAnswer(nil); err == nil {
			o.say(number, 'o', []byte(answer.SDP)) // before the addresses, which come from here on
			err = peer.SetLocalDescription(answer)
		}
	}
	if err != nil {
		peer.Close()
		return nil, err
	}
	go func() {
		counted, relayed := uint64(0), false
		for n := 1; ; n++ {
			time.Sleep(beat)
			if peer.ConnectionState() == webrtc.PeerConnectionStateClosed {
				return
			}
			s.Lock()
			lost := s.up && time.Since(s.heard) > silence
			if lost {
				s.up = false
			}
			s.Unlock()
			if lost {
				o.say(number, 'd', nil)
			}
			if n%4 == 0 {
				ice := peer.SCTP().Transport().ICETransport()
				all := total(peer)
				pair, _ := ice.GetSelectedCandidatePair()
				through := pair != nil && pair.Local != nil && pair.Local.Typ == webrtc.ICECandidateTypeRelay
				if through || relayed { // what went before it was noticed counts as well
					still := byte(0)
					if through {
						still = 1
					}
					o.say(number, 'r', append(binary.LittleEndian.AppendUint64(nil, all-counted), still))
				}
				counted, relayed = all, through
			}
			// Not onto what waits already: they would all come at once later.
			if channel := s.channels['b']; channel.ReadyState() == webrtc.DataChannelStateOpen && channel.BufferedAmount() < 1<<16 {
				channel.Send(binary.LittleEndian.AppendUint64(nil, uint64(time.Since(begin))))
			}
		}
	}()
	return s, nil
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
	if channel.ReadyState() != webrtc.DataChannelStateOpen {
		return
	}
	if kind != 'p' {
		if channel.BufferedAmount() < 1<<18 { // the same goes over TCP
			channel.Send(body)
		}
		return
	}
	number, body := body[:4], body[4:]
	for at := 0; at < len(body); at += piece {
		part := append(make([]byte, 0, 12+piece), number...)
		part = binary.LittleEndian.AppendUint32(part, uint32(len(body)))
		part = binary.LittleEndian.AppendUint32(part, uint32(at))
		if channel.Send(append(part, body[at:min(at+piece, len(body))]...)) != nil {
			return
		}
	}
}

func main() {
	settings := webrtc.SettingEngine{}
	settings.SetICEMulticastDNSMode(ice.MulticastDNSModeDisabled)
	settings.SetICETimeouts(5*time.Second, 20*time.Second, time.Second)
	settings.SetSCTPMinCwnd(least)
	settings.SetSCTPRTOMax(time.Second)
	settings.SetSCTPMaxReceiveBufferSize(1 << 20)
	settings.SetIncludeLoopbackCandidate(os.Getenv("WEBNT_UDP_LOOPBACK") != "") // for tests
	api := webrtc.NewAPI(webrtc.WithSettingEngine(settings))
	var servers, relays []webrtc.ICEServer
	if len(os.Args) > 1 && os.Args[1] != "" {
		for _, one := range strings.Split(os.Args[1], ",") {
			servers = append(servers, webrtc.ICEServer{URLs: []string{"stun:" + one}})
		}
	}
	o, in := &out{to: bufio.NewWriterSize(os.Stdout, 1<<16)}, bufio.NewReaderSize(os.Stdin, 1<<16)
	var sides [2]*side
	var early [2][]webrtc.ICECandidateInit
	for {
		var head [6]byte
		if _, err := io.ReadFull(in, head[:]); err != nil {
			return
		}
		size, number, kind := binary.LittleEndian.Uint32(head[:]), head[4], head[5]
		if size < 2 || size > most || number > 1 {
			return
		}
		body := make([]byte, size-2)
		if _, err := io.ReadFull(in, body); err != nil {
			return
		}
		switch s := sides[number]; kind {
		case 't':
			if json.Unmarshal(body, &relays) != nil {
				relays = nil
			}
		case 'o': // also when the page tries again
			s.close()
			sides[number] = nil
			made, err := connect(api, append(append([]webrtc.ICEServer{}, servers...), relays...), number, string(body), o)
			if err != nil {
				os.Stderr.WriteString("pntudp: " + err.Error() + "\n")
				early[number] = nil
				continue
			}
			sides[number] = made
			for _, one := range early[number] {
				made.peer.AddICECandidate(one)
			}
			early[number] = nil
		case 'c':
			var one webrtc.ICECandidateInit
			if json.Unmarshal(body, &one) != nil {
				continue
			}
			if s != nil {
				s.peer.AddICECandidate(one)
			} else if len(early[number]) < 50 {
				early[number] = append(early[number], one)
			}
		case 's', 'a', 'p':
			if s != nil && (kind != 'p' || len(body) > 4) {
				s.send(kind, body)
			}
		}
	}
}
