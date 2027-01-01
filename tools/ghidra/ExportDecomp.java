// Post-analysis: decompile every function and write C to the file given as the first
// script argument; also writes "<file>.funcs.tsv" with address, size, name, callers.
// @category FUN68
import ghidra.app.decompiler.DecompInterface;
import ghidra.app.decompiler.DecompileOptions;
import ghidra.app.decompiler.DecompileResults;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.listing.Function;
import java.io.PrintWriter;

public class ExportDecomp extends GhidraScript {
    @Override
    public void run() throws Exception {
        String out = getScriptArgs().length > 0 ? getScriptArgs()[0] : "/tmp/decomp.c";
        DecompInterface d = new DecompInterface();
        DecompileOptions o = new DecompileOptions();
        o.grabFromProgram(currentProgram);
        o.setRespectReadOnly(true);
        d.setOptions(o);
        d.openProgram(currentProgram);
        try (PrintWriter w = new PrintWriter(out, "UTF-8");
             PrintWriter t = new PrintWriter(out + ".funcs.tsv", "UTF-8")) {
            t.println("addr\tsize\tname\tcallers");
            for (Function f : currentProgram.getFunctionManager().getFunctions(true)) {
                t.println(f.getEntryPoint() + "\t" + f.getBody().getNumAddresses() + "\t" + f.getName()
                        + "\t" + f.getCallingFunctions(monitor).size());
                DecompileResults r = d.decompileFunction(f, 60, monitor);
                w.println("// ===== " + f.getName() + " @ " + f.getEntryPoint());
                if (r != null && r.decompileCompleted()) w.println(r.getDecompiledFunction().getC());
                else w.println("// decompile failed: " + (r == null ? "null" : r.getErrorMessage()));
            }
        }
        d.dispose();
        println("decompiled to " + out);
    }
}
