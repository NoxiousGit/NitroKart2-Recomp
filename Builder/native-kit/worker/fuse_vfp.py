"""Support the ARMv6 scalar VFP aliases used by the game's fixed-point conversion."""
from dataclasses import replace


def map_aliases(code, lower):
    # Use a disjoint key during the original lowerer's slot inventory. The generated
    # loads/stores below address the actual shared d6/d7 storage, including its other lane.
    registers = {}
    for insn in code.values():
        for _, dst, args, _ in insn.ops:
            for n in (dst,*args):
                if n and n.space == "register" and n.name in ("s12","s13","s14"):
                    index = int(n.name[1:])
                    if n.size != 4 or n.address != 0x300+4*index:
                        raise ValueError(f"Unexpected SLEIGH alias {n}")
                    registers[n] = replace(n,address=0x10000+4*index)
    return {pc: replace(insn,ops=[(op,registers.get(dst,dst),[registers.get(n,n) for n in args],user)
                for op,dst,args,user in insn.ops]) for pc,insn in code.items()}


class FuseVfp:
    def __init__(self,*args,**kwargs):
        super().__init__(*args,**kwargs)
        for name in ("s12","s13","s14"):
            lane=self.regs.get(name)
            if lane is None: continue
            index=int(name[1:])//2
            key=f"d{index}"
            if key not in self.regs:
                parent=replace(lane,address=0x300+8*index,size=8,name=key)
                ptr=f"%fuse_{key}_slot"
                self.allocations["register",parent]=(ptr,parent)
                self.slots[None,parent]=ptr
                self.regs[key]=parent

    def lane_ptr(self, n):
        index = int(n.name[1:])
        base = self.regs["d"+str(index//2)]
        return self.value(f"getelementptr i8, ptr {self.slot(base)}, i32 {(index%2)*4}")

    def read(self,n):
        if n.space=="register" and n.name in ("s12","s13","s14"):
            return self.value(f"load i32, ptr {self.lane_ptr(n)}, align 1")
        return super().read(n)

    def write(self,n,value):
        if n.space=="register" and n.name in ("s12","s13","s14"):
            self.emit(f"store i32 {value}, ptr {self.lane_ptr(n)}, align 1")
            if self.local_values is not None:
                self.local_values.pop(self.regs["d"+str(int(n.name[1:])//2)],None)
            return
        super().write(n,value)

    def operation(self,op,dst,args,user,index,next_label):
        if user=="software_bkpt":
            self.emit(f"ret i32 {0x1000000+self.insn.pc}")
            return True
        if user=="VectorUnsignedToFloat" and dst.size==8 and args[1].size==4:
            # Every unsigned 32-bit integer is exactly representable in binary64.
            value=self.value(f"uitofp i32 {self.read(args[1])} to double")
            self.write(dst,self.value(f"bitcast double {value} to i64"))
        elif user=="VectorFloatToSigned" and dst.size==4 and args[1].size==8 and args[2].space=="const" and args[2].address==3:
            intrinsic="@llvm.fptosi.sat.i32.f64"
            self.intrinsics.add(f"declare i32 {intrinsic}(double)")
            value=self.value(f"bitcast i64 {self.read(args[1])} to double")
            self.write(dst,self.value(f"call i32 {intrinsic}(double {value})"))
        elif op=="FLOAT_MULT" and dst.size==8 and all(n.size==8 for n in args):
            a,b=[self.value(f"bitcast i64 {self.read(n)} to double") for n in args]
            value=self.value(f"fmul double {a}, {b}")
            self.write(dst,self.value(f"bitcast double {value} to i64"))
        else:
            return super().operation(op,dst,args,user,index,next_label)
        return False

    def render(self):
        ir=super().render()
        # Preserve the caller-saved bank across dispatch into the native service layer.
        # The original lowerer already carries the callee-saved d8..d15 bank.
        init,save=[],[]
        for i in (6,7):
            n=self.regs.get(f"d{i}")
            if not n: continue
            ptr=self.slots[None,n]
            address=f"%fuse_d{i}"
            init.extend([f"  {address} = getelementptr i8, ptr %memory, i32 {self.memory_size+64+(i-6)*8}",
                         f"  %in_d{i} = load i64, ptr {address}, align 1", f"  store i64 %in_d{i}, ptr {ptr}, align 1"])
            save.extend([f"  %out_d{i} = load i64, ptr {ptr}, align 1",f"  store i64 %out_d{i}, ptr {address}, align 1"])
        if init:
            # Slot allocas dominate this first read of the incoming CPSR.
            lines=ir.splitlines()
            first=next(i for i,line in enumerate(lines) if "getelementptr i32, ptr %state, i32 16" in line)
            lines[first:first]=init
            at=lines.index("done:")+1
            lines[at:at]=save
            ir="\n".join(lines)+"\n"
        return ir
