/* Inspect the actual pre-optimization bytecode used by the task runner.
 * A tiny closed vocabulary makes unknown pointer producers a rejection. */
#include "task_contract.h"
#include <llvm-c/BitReader.h>
#include <llvm-c/Core.h>

typedef struct {
  LLVMValueRef function;
  size_t limit[3];
  unsigned char written[4096];
} policy;

static int byte_type(LLVMTypeRef t) {
  return LLVMGetTypeKind(t) == LLVMIntegerTypeKind && LLVMGetIntTypeWidth(t) == 8;
}

/* A chain of constant, forward byte offsets can never change owner. */
static int region(policy *p, LLVMValueRef addr, size_t *offset) {
  *offset = 0;
  while (LLVMIsAGetElementPtrInst(addr)) {
    if (LLVMGetNumOperands(addr) != 2 || !byte_type(LLVMGetGEPSourceElementType(addr))) return -1;
    LLVMValueRef index = LLVMGetOperand(addr, 1);
    if (!LLVMIsAConstantInt(index) || LLVMGetIntTypeWidth(LLVMTypeOf(index)) != 64) return -1;
    unsigned long long delta = LLVMConstIntGetZExtValue(index);
    if (delta >= 4096 - *offset) return -1;
    *offset += (size_t)delta;
    addr = LLVMGetOperand(addr, 0);
  }
  for (int i = 0; i < 3; i++)
    if (addr == LLVMGetParam(p->function, (unsigned)i) && *offset < p->limit[i]) return i;
  return -1;
}

static const char *inspect_op(policy *p, LLVMValueRef v) {
  LLVMOpcode op = LLVMGetInstructionOpcode(v);
  size_t offset;
  switch (op) {
    case LLVMRet: return LLVMGetNumOperands(v) ? "return escapes the call" : NULL;
    case LLVMGetElementPtr:
      return region(p, v, &offset) < 0 ? "unbounded byte offset" : NULL;
    case LLVMLoad: case LLVMStore: {
      int write = op == LLVMStore;
      int owner = region(p, LLVMGetOperand(v, (unsigned)write), &offset);
      if (owner < 0) return "untracked address";
      if (LLVMGetVolatile(v) || LLVMGetOrdering(v) != LLVMAtomicOrderingNotAtomic ||
          LLVMGetAlignment(v) > 1) return "unsupported access mode";
      LLVMValueRef value = write ? LLVMGetOperand(v, 0) : v;
      if (!byte_type(LLVMTypeOf(value)) || LLVMIsUndef(value) || LLVMIsPoison(value) ||
          LLVMIsAConstantExpr(value)) return "expected one defined byte";
      if (write && owner == 0) return "write to borrowed input";
      if (!write && owner == 1) return "read from write-only output";
      if (write && owner == 1) p->written[offset] = 1;
      return NULL;
    }
    case LLVMAdd: case LLVMSub: case LLVMMul: case LLVMAnd: case LLVMOr: case LLVMXor:
    case LLVMShl: case LLVMLShr: case LLVMAShr: case LLVMZExt: case LLVMSExt:
    case LLVMTrunc: case LLVMICmp: case LLVMSelect:
      if (LLVMGetTypeKind(LLVMTypeOf(v)) != LLVMIntegerTypeKind) return "non-integer result";
      for (int i = 0; i < LLVMGetNumOperands(v); i++) {
        LLVMValueRef a = LLVMGetOperand(v, (unsigned)i);
        if (LLVMGetTypeKind(LLVMTypeOf(a)) != LLVMIntegerTypeKind || LLVMIsUndef(a) ||
            LLVMIsPoison(a) || LLVMIsAConstantExpr(a)) return "non-local operand";
      }
      return NULL;
    default: return "operation outside the fixed-borrow profile";
  }
}

static const char *inspect(LLVMModuleRef module, const char *name, cap_widths widths) {
  size_t bytes;
  LLVMGetModuleInlineAsm(module, &bytes);
  if (bytes || LLVMGetFirstGlobal(module) || LLVMGetFirstGlobalAlias(module) ||
      LLVMGetFirstGlobalIFunc(module)) return "global storage or assembly";
  LLVMValueRef f = LLVMGetFirstFunction(module);
  if (!f || f != LLVMGetNamedFunction(module, name) || LLVMGetNextFunction(f))
    return "expected a single leaf kernel";
  LLVMTypeRef type = LLVMGlobalGetValueType(f);
  if (LLVMCountParams(f) != 3 || LLVMIsFunctionVarArg(type) || LLVMGetFunctionCallConv(f) ||
      LLVMGetTypeKind(LLVMGetReturnType(type)) != LLVMVoidTypeKind || LLVMCountBasicBlocks(f) != 1)
    return "expected a straight-line void kernel";
  policy p = {.function = f, .limit = {widths.input, widths.output, widths.scratch}};
  for (unsigned i = 0; i < 3; i++) {
    LLVMTypeRef arg = LLVMTypeOf(LLVMGetParam(f, i));
    if (LLVMGetTypeKind(arg) != LLVMPointerTypeKind || LLVMGetPointerAddressSpace(arg))
      return "expected three local byte ranges";
  }
  for (LLVMValueRef v = LLVMGetFirstInstruction(LLVMGetEntryBasicBlock(f)); v; v = LLVMGetNextInstruction(v)) {
    const char *bad = inspect_op(&p, v);
    if (bad) return bad;
  }
  for (size_t i = 0; i < widths.output; i++) if (!p.written[i]) return "incomplete output";
  return NULL;
}

int main(int argc, char **argv) {
  cap_widths w;
  if (argc != 4 || !contract(argv[1], &w)) {
    puts("invalid task.tsv");
    return 1;
  }
  LLVMMemoryBufferRef buffer;
  LLVMModuleRef module;
  char *error = NULL;
  if (LLVMCreateMemoryBufferWithContentsOfFile(argv[3], &buffer, &error)) {
    LLVMDisposeMessage(error);
    return 2;
  }
  int failed = LLVMParseBitcode2(buffer, &module);
  LLVMDisposeMemoryBuffer(buffer);
  if (failed) return 2;
  const char *why = inspect(module, argv[2], w);
  if (why) puts(why);
  else printf("fixed borrows, input %zu, output %zu, private scratch %zu bytes\n", w.input, w.output, w.scratch);
  LLVMDisposeModule(module);
  return why ? 1 : 0;
}
