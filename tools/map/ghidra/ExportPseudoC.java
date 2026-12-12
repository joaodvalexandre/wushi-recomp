// Writes Ghidra's pseudo-C of every function, one file per 0x10000 bytes of addresses
// (<folder>/pseudo_<high bits>.c), each function headed by its entry and name. A first draft for the
// decompilation, not the decompiled source. Usage (headless): -postScript ExportPseudoC.java <folder>
// @category MKSM

import java.io.File;
import java.io.PrintWriter;
import java.util.HashMap;
import java.util.Map;

import ghidra.app.decompiler.DecompInterface;
import ghidra.app.decompiler.DecompileOptions;
import ghidra.app.decompiler.DecompileResults;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.listing.Function;
import ghidra.program.model.listing.FunctionIterator;

public class ExportPseudoC extends GhidraScript {
    @Override
    protected void run() throws Exception {
        String[] args = getScriptArgs();
        File folder = new File(args.length > 0 ? args[0] : "pseudo");
        folder.mkdirs();
        DecompInterface decompiler = new DecompInterface();
        decompiler.setOptions(new DecompileOptions());
        decompiler.openProgram(currentProgram);
        Map<Long, PrintWriter> files = new HashMap<>();
        int done = 0, failed = 0;
        try {
            FunctionIterator functions = currentProgram.getFunctionManager().getFunctions(true);
            while (functions.hasNext() && !monitor.isCancelled()) {
                Function function = functions.next();
                long block = function.getEntryPoint().getOffset() >>> 16;
                PrintWriter out = files.get(block);
                if (out == null) {
                    out = new PrintWriter(new File(folder, String.format("pseudo_%04x.c", block)), "UTF-8");
                    files.put(block, out);
                }
                out.println("// ==== " + function.getEntryPoint() + " " + function.getName());
                DecompileResults results = decompiler.decompileFunction(function, 60, monitor);
                if (results != null && results.decompileCompleted()) {
                    out.println(results.getDecompiledFunction().getC());
                    ++done;
                } else {
                    out.println("// decompilation failed: "
                            + (results != null ? results.getErrorMessage() : "no result"));
                    ++failed;
                }
            }
        } finally {
            for (PrintWriter out : files.values())
                out.close();
            decompiler.dispose();
        }
        println("ExportPseudoC: " + done + " functions decompiled, " + failed + " failed, into " + folder);
    }
}
