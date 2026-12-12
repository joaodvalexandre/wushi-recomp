// Writes the inventory of the program's functions as tab-separated lines:
// entry, name, size in bytes, number of callers, callees (entries), strings referenced (quoted, | separated).
// Usage (headless): -postScript ExportInventory.java <output file>
// @category MKSM

import java.io.PrintWriter;
import java.util.Set;
import java.util.TreeSet;

import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.data.StringDataInstance;
import ghidra.program.model.listing.Data;
import ghidra.program.model.listing.Function;
import ghidra.program.model.listing.FunctionIterator;
import ghidra.program.model.listing.Instruction;
import ghidra.program.model.listing.InstructionIterator;
import ghidra.program.model.symbol.Reference;

public class ExportInventory extends GhidraScript {
    @Override
    protected void run() throws Exception {
        String[] args = getScriptArgs();
        String output = args.length > 0 ? args[0] : "inventory.tsv";
        try (PrintWriter out = new PrintWriter(output, "UTF-8")) {
            out.println("entry\tname\tsize\tcallers\tcallees\tstrings");
            FunctionIterator functions = currentProgram.getFunctionManager().getFunctions(true);
            int count = 0;
            while (functions.hasNext() && !monitor.isCancelled()) {
                Function function = functions.next();
                Set<String> callees = new TreeSet<>();
                for (Function callee : function.getCalledFunctions(monitor))
                    callees.add(callee.getEntryPoint().toString());
                int callers = function.getCallingFunctions(monitor).size();
                Set<String> strings = new TreeSet<>();
                InstructionIterator instructions = currentProgram.getListing().getInstructions(function.getBody(), true);
                while (instructions.hasNext()) {
                    Instruction instruction = instructions.next();
                    for (Reference reference : instruction.getReferencesFrom()) {
                        Address to = reference.getToAddress();
                        Data data = currentProgram.getListing().getDataAt(to);
                        if (data == null || !data.hasStringValue())
                            continue;
                        String value = StringDataInstance.getStringDataInstance(data).getStringValue();
                        if (value != null)
                            strings.add("\"" + value.replace("\t", "\\t").replace("\n", "\\n").replace("\r", "\\r")
                                    .replace("|", "\\|") + "\"");
                    }
                }
                out.println(function.getEntryPoint() + "\t" + function.getName() + "\t"
                        + function.getBody().getNumAddresses() + "\t" + callers + "\t" + String.join(",", callees)
                        + "\t" + String.join("|", strings));
                ++count;
            }
            println("ExportInventory: " + count + " functions written to " + output);
        }
    }
}
