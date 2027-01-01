// Create functions at the given addresses (if missing) and decompile them.
// Args: <out.c> <hexaddr> [<hexaddr> ...]
// @category FUN68
import ghidra.app.decompiler.DecompInterface;
import ghidra.app.decompiler.DecompileOptions;
import ghidra.app.decompiler.DecompileResults;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.Function;
import java.io.PrintWriter;

public class DecompAt extends GhidraScript {
    @Override
    public void run() throws Exception {
        String[] a = getScriptArgs();
        for (int i = 1; i < a.length; i++) {
            Address at = toAddr(Long.parseLong(a[i].replace("0x", ""), 16));
            disassemble(at);
            if (getFunctionAt(at) == null) createFunction(at, null);
        }
        DecompInterface d = new DecompInterface();
        DecompileOptions o = new DecompileOptions();
        o.grabFromProgram(currentProgram);
        o.setRespectReadOnly(true);
        d.setOptions(o);
        d.openProgram(currentProgram);
        try (PrintWriter w = new PrintWriter(a[0], "UTF-8")) {
            for (int i = 1; i < a.length; i++) {
                Function f = getFunctionAt(toAddr(Long.parseLong(a[i].replace("0x", ""), 16)));
                if (f == null) { w.println("// no function at " + a[i]); continue; }
                DecompileResults r = d.decompileFunction(f, 60, monitor);
                w.println("// ===== " + f.getName() + " @ " + f.getEntryPoint());
                w.println(r != null && r.decompileCompleted() ? r.getDecompiledFunction().getC() : "// failed");
            }
        }
        d.dispose();
    }
}
