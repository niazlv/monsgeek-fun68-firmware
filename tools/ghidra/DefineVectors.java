// Pre-analysis: create functions from the bootloader and application vector tables
// of the FUN68 RY5088 (AT32F405) raw image loaded at 0x08000000.
// @category FUN68
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.symbol.SourceType;

public class DefineVectors extends GhidraScript {
    private void table(long base, int count, long lo, long hi, String prefix) throws Exception {
        for (int i = 0; i < count; i++) {
            Address slot = toAddr(base + 4L * i);
            long v = getInt(slot) & 0xFFFFFFFFL;
            try { createDWord(slot); } catch (Exception e) { /* already defined */ }
            if (i == 0) {
                createLabel(slot, prefix + "initial_sp", true, SourceType.USER_DEFINED);
                continue;
            }
            if ((v & 1) == 0 || v < lo || v >= hi) continue;
            Address target = toAddr(v & ~1L);
            String name = prefix + (i == 1 ? "Reset" : (i < 16 ? "exc" + i : "irq" + (i - 16)));
            disassemble(target);
            if (getFunctionAt(target) == null) createFunction(target, name);
            else getFunctionAt(target).setName(name, SourceType.USER_DEFINED);
        }
    }

    @Override
    public void run() throws Exception {
        // Flash is read-only at run time: lets the decompiler inline literal-pool constants.
        for (ghidra.program.model.mem.MemoryBlock b : currentProgram.getMemory().getBlocks()) {
            b.setWrite(false);
            b.setExecute(true);
            b.setName("flash");
        }
        long imageEnd = 0x08000000L + currentProgram.getMemory().getSize();
        table(0x08000000L, 128, 0x08000000L, 0x08005000L, "bl_");
        table(0x08005200L, 128, 0x08005200L, imageEnd, "app_");
        createLabel(toAddr(0x08005000L), "app_header_chip_id", true, SourceType.USER_DEFINED);
        createLabel(toAddr(0x08004800L), "iap_mailbox", true, SourceType.USER_DEFINED);
    }
}
