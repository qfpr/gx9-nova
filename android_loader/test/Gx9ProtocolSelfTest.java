import com.lumix.gx9novaloader.Gx9Protocol;

public class Gx9ProtocolSelfTest {
    public static void main(String[] args) {
        System.out.println("COLD_BL=" + Gx9Protocol.toHex(
            Gx9Protocol.encodeThumbBl(Gx9Protocol.COLD_ENTRY_ADDR, Gx9Protocol.COLD_BOOT_ADDR)));
        System.out.println("PERM_BL_V2=" + Gx9Protocol.toHex(
            Gx9Protocol.encodeThumbBl(Gx9Protocol.KEY_ENTRY_ADDR, Gx9Protocol.PERM_STUB_ADDR)));
        System.out.println("STUB_JUMP_V2=" + Gx9Protocol.toHex(Gx9Protocol.STUB_JUMP_V2));
        System.out.println("READ_PKT=" + Gx9Protocol.toHex(
            Gx9Protocol.buildRead1KPacket(Gx9Protocol.SERVICE_BASE + 0x03F6D000L)));
        System.out.println("WRITE_PKT=" + Gx9Protocol.toHex(
            Gx9Protocol.buildWriteHalfwordPacket(Gx9Protocol.SERVICE_BASE + 0x04762000L, 0xB5F8)));
    }
}
