# WireGuard tunnel: lwIP (BSD) + wireguard-lwip (BSD), fetched by ../scripts/get_deps.sh. Included by the Makefile.
WGV     = ../deps
WGINC   = -Iwgport -I$(WGV)/lwip/src/include -I$(WGV)/wireguard-lwip/src
LWSRC   = def inet_chksum init ip mem memp netif pbuf stats sys tcp tcp_in tcp_out timeouts udp ipv4/icmp ipv4/ip4 ipv4/ip4_addr ipv4/ip4_frag
WGLSRC  = wireguard wireguardif crypto crypto/refc/blake2s crypto/refc/chacha20 crypto/refc/chacha20poly1305 crypto/refc/poly1305-donna crypto/refc/x25519
# wireguardif talks to "lwIP UDP": its calls are redirected to a Linux socket (wg.c), without touching the library
WGREDIR = -Dudp_new=wgs_udp_new -Dudp_bind=wgs_udp_bind -Dudp_bind_netif=wgs_udp_bind_netif -Dudp_remove=wgs_udp_remove \
          -Dudp_recv=wgs_udp_recv -Dudp_sendto=wgs_udp_sendto
WGOBJ   = $(addprefix $(OUT)/lwip/,$(addsuffix .o,$(LWSRC))) $(addprefix $(OUT)/wgl/,$(addsuffix .o,$(WGLSRC)))

$(OUT)/lwip/%.o: $(WGV)/lwip/src/core/%.c wgport/lwipopts.h wgport/arch/cc.h
	@mkdir -p $(dir $@)
	@$(CC) $(CFLAGS) $(WGINC) -c $< -o $@
$(OUT)/wgl/%.o: $(WGV)/wireguard-lwip/src/%.c wgport/lwipopts.h wgport/arch/cc.h
	@mkdir -p $(dir $@)
	@$(CC) $(CFLAGS) $(WGINC) $(WGEXTRA) -w -c $< -o $@
$(OUT)/wgl/wireguardif.o: WGEXTRA = $(WGREDIR)
$(OUT)/wg.o: CFLAGS += $(WGINC)
$(OUT)/wg.o: wg.h wgport/lwipopts.h

# test bench of the tunnel, to run on the device: test_wg <conf> <host> <port> <path> [times] [state]
test_wg: tools/test_wg.c $(OUT)/wg.o $(WGOBJ)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $^
