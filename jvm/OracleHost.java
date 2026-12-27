import java.io.*;
import java.nio.charset.StandardCharsets;

/** A single loaded Java oracle. Only stateless adapters may opt into this process. */
public final class OracleHost {
    public static void main(String[] args) throws Exception {
        var invoke = Class.forName(args[0]).getMethod("main", String[].class);
        var control = new BufferedReader(new InputStreamReader(System.in, StandardCharsets.UTF_8));
        var reply = System.out;
        System.setOut(System.err);
        for (String dir; (dir = control.readLine()) != null;) {
            invoke.invoke(null, (Object) new String[] { dir + "/in", dir + "/out", args[1] });
            reply.println("done");
            if (reply.checkError()) throw new IOException("worker disconnected");
        }
    }
}
