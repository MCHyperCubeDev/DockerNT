// A relay (TURN) for tests, which tells from where it was asked (STUN) as well: relay IP PORT USER PASSWORD. It listens on 0.0.0.0.
package main

import (
	"log"
	"net"
	"os"

	"github.com/pion/turn/v5"
)

func main() {
	ip, port, user, password := os.Args[1], os.Args[2], os.Args[3], os.Args[4]
	listener, err := net.ListenPacket("udp4", "0.0.0.0:"+port)
	if err != nil {
		log.Fatal(err)
	}
	const realm = "test"
	_, err = turn.NewServer(turn.ServerConfig{
		Realm: realm,
		AuthHandler: func(ra *turn.RequestAttributes) (string, []byte, bool) {
			return ra.Username, turn.GenerateAuthKey(user, realm, password), ra.Username == user
		},
		PacketConnConfigs: []turn.PacketConnConfig{{
			PacketConn:            listener,
			RelayAddressGenerator: &turn.RelayAddressGeneratorStatic{RelayAddress: net.ParseIP(ip), Address: "0.0.0.0"},
		}},
	})
	if err != nil {
		log.Fatal(err)
	}
	select {}
}
