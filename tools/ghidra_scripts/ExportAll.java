// Exports the full listing (disassembly + data) and decompiled C of every
// function of the current program to <outdir>/<program>.asm and .c
// usage (headless): -postScript ExportAll.java <outdir>
// @category ArmourGeddon
import java.io.File;
import java.io.PrintWriter;

import ghidra.app.decompiler.DecompInterface;
import ghidra.app.decompiler.DecompileResults;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.listing.*;
import ghidra.program.model.mem.MemoryBlock;
import ghidra.program.model.symbol.Symbol;

public class ExportAll extends GhidraScript {
    @Override
    public void run() throws Exception {
        String[] args = getScriptArgs();
        File outDir = new File(args.length > 0 ? args[0] : ".");
        outDir.mkdirs();
        String name = currentProgram.getName();
        Listing listing = currentProgram.getListing();

        try (PrintWriter asm = new PrintWriter(new File(outDir, name + ".asm"), "UTF-8")) {
            for (MemoryBlock b : currentProgram.getMemory().getBlocks()) {
                asm.printf("; ===== block %s %s-%s%n", b.getName(), b.getStart(), b.getEnd());
                if (!b.isInitialized()) continue;
                CodeUnitIterator it = listing.getCodeUnits(b.getStart(), true);
                while (it.hasNext() && !monitor.isCancelled()) {
                    CodeUnit cu = it.next();
                    if (!b.contains(cu.getAddress())) break;
                    Function f = listing.getFunctionAt(cu.getAddress());
                    if (f != null) asm.printf("%n; ---- function %s%n", f.getName());
                    Symbol s = cu.getPrimarySymbol();
                    if (s != null) asm.printf("%s:%n", s.getName());
                    if (cu instanceof Data && !((Data) cu).isDefined()) {
                        asm.printf("  %s  db %02x%n", cu.getAddress(), ((Data) cu).getBytes()[0] & 0xff);
                    } else {
                        asm.printf("  %s  %s%n", cu.getAddress(), cu.toString());
                    }
                }
            }
        }

        DecompInterface di = new DecompInterface();
        di.openProgram(currentProgram);
        try (PrintWriter c = new PrintWriter(new File(outDir, name + ".c"), "UTF-8")) {
            for (Function f : listing.getFunctions(true)) {
                if (monitor.isCancelled()) break;
                DecompileResults r = di.decompileFunction(f, 60, monitor);
                c.printf("%n// ==== %s @ %s%n", f.getName(), f.getEntryPoint());
                if (r != null && r.decompileCompleted()) c.println(r.getDecompiledFunction().getC());
                else c.println("// decompile failed: " + (r == null ? "" : r.getErrorMessage()));
            }
        }
        di.dispose();
    }
}
