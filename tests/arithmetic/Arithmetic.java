import java.io.*;
import java.nio.*;
import java.nio.charset.StandardCharsets;
import java.util.Random;

/** Test-only JVM authority for exact result bytes. A zero divisor is signalled separately. */
public final class Arithmetic {
    private static final ByteBuffer bytes = ByteBuffer.allocate(128).order(ByteOrder.LITTLE_ENDIAN);
    private static void row(OutputStream out) throws IOException {
        int n = bytes.position();
        out.write(n);
        out.write(0);
        out.write(0);
        out.write(0);
        out.write(bytes.array(), 0, n);
        bytes.clear();
    }

    private static void check(OutputStream out, long a, long b) throws IOException {
        bytes.putLong(a).putLong(b);
        row(out);
        double value = Double.longBitsToDouble(a);
        int x = (int)a, y = (int)b;
        bytes.putInt(x+y).putInt(x-y).putInt(x*y).putInt(x<<b).putInt(x>>b).putInt(x>>>b);
        bytes.putInt(y == 0 ? 0 : x/y).putInt(y == 0 ? 0 : x%y).putInt(y == 0 ? 0 : 1);
        bytes.putInt((int)value);
        bytes.putLong(a+b).putLong(a-b).putLong(a*b).putLong(a<<b).putLong(a>>b).putLong(a>>>b);
        bytes.putLong(b == 0 ? 0 : a/b).putLong(b == 0 ? 0 : a%b).putLong(b == 0 ? 0 : 1);
        bytes.putLong((long)value);
        row(out);
    }

    public static void main(String[] args) throws IOException {
        long[] edge = {0, 1, -1, 2, -2, 31, 32, 33, -32, 63, 64, 65, -65, Integer.MIN_VALUE,
                       Integer.MAX_VALUE, Long.MIN_VALUE, Long.MAX_VALUE, 0xffffffffL, 0x100000000L};
        double[] fp = {Double.NaN, Double.POSITIVE_INFINITY, Double.NEGATIVE_INFINITY, -0.0,
                       1.75, -1.75, Math.nextDown(0x1p31), 0x1p31, -0x1p31, Math.nextUp(-0x1p31),
                       Math.nextDown(0x1p63), 0x1p63, -0x1p63, Math.nextUp(-0x1p63)};
        try (var out = new BufferedOutputStream(new FileOutputStream(args[0]))) {
            bytes.put("JVM integer operators v1".getBytes(StandardCharsets.UTF_8));
            row(out);
            for (long a : edge) for (long b : edge) check(out, a, b);
            for (double number : fp) check(out, Double.doubleToRawLongBits(number), -1);
            Random random = new Random(173);
            for (int i=0; i<3200; i++) check(out, random.nextLong(), random.nextLong());
        }
    }
}
