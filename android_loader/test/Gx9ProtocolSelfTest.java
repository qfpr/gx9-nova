import com.lumix.gx9novaloader.Gx9Protocol;

public class Gx9ProtocolSelfTest {
    public static void main(String[] args) {
        System.out.println("COLD_BL=" + Gx9Protocol.toHex(
            Gx9Protocol.encodeThumbBl(Gx9Protocol.COLD_ENTRY_ADDR, Gx9Protocol.COLD_BOOT_ADDR)));
        System.out.println("READ_PKT=" + Gx9Protocol.toHex(
            Gx9Protocol.buildRead1KPacket(Gx9Protocol.SERVICE_BASE + 0x03F6D000L)));
        System.out.println("WRITE_PKT=" + Gx9Protocol.toHex(
            Gx9Protocol.buildWriteHalfwordPacket(Gx9Protocol.SERVICE_BASE + 0x04760000L, 0xB5F8)));
    }
}
