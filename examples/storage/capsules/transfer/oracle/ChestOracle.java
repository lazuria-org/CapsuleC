import java.io.*;
import java.nio.*;
import java.nio.file.*;
import static java.nio.charset.StandardCharsets.UTF_8;

/** Ask the local server's chest for items. The caller specifies the destination policy. */
public final class ChestOracle {
  private static int field(byte[] raw, int i) {
    return i < raw.length ? Byte.toUnsignedInt(raw[i]) % 65 : 0;
  }

  private static String query(byte[] raw) {
    int stock = field(raw, 0), held = field(raw, 1), requested = field(raw, 2);
    gk chest = new gk();
    if (stock > 0) chest.a(0, new fy(1, stock, 0));
    int count = Math.min(requested, chest.d() - held);
    fy taken = count > 0 ? chest.a(0, count) : null;
    fy left = chest.d_(0);
    return (left == null ? 0 : left.a) + " " + (held + (taken == null ? 0 : taken.a));
  }

  private static void put(DataOutputStream out, String text) throws IOException {
    byte[] bytes = text.getBytes(UTF_8);
    out.writeInt(Integer.reverseBytes(bytes.length));
    out.write(bytes);
  }

  public static void main(String[] args) throws IOException {
    ByteBuffer in = ByteBuffer.wrap(Files.readAllBytes(Path.of(args[0]))).order(ByteOrder.LITTLE_ENDIAN);
    try (DataOutputStream out = new DataOutputStream(new BufferedOutputStream(Files.newOutputStream(Path.of(args[1]))))) {
      put(out, args[2] + ", java " + System.getProperty("java.version"));
      while (in.hasRemaining()) {
        int n = in.getInt();
        if (n < 0 || n > 65536 || n > in.remaining()) throw new IOException("invalid moment");
        byte[] raw = new byte[n];
        in.get(raw);
        put(out, query(raw));
      }
    }
  }
}
