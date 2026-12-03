import re
TOK=re.compile(r'\(|\)|"(?:[^"\\]|\\.)*"|[^\s()]+')
def parse(text):
    stack=[[]]
    for m in TOK.finditer(text):
        t=m.group(0)
        if t=='(': stack.append([])
        elif t==')':
            e=stack.pop(); stack[-1].append(e)
        else: stack[-1].append(t)
    return stack[0]
def dump(e):
    if isinstance(e,list): return '('+' '.join(dump(x) for x in e)+')'
    return e
def unq(s): return s[1:-1] if s.startswith('"') else s
def find(e,key): return [x for x in e if isinstance(x,list) and x and x[0]==key]
def libsym(lib,name):
    tree=parse(open(f'/usr/share/kicad/symbols/{lib}.kicad_sym').read())[0]
    for s in find(tree,'symbol'):
        if unq(s[1])==name: return s
def pins(sym):
    out=[]
    def walk(e):
        for x in e:
            if isinstance(x,list):
                if x and x[0]=='pin':
                    at=find(x,'at')[0]; num=unq(find(x,'number')[0][1]); nm=unq(find(x,'name')[0][1])
                    out.append(dict(num=num,name=nm,x=float(at[1]),y=float(at[2]),rot=float(at[3]) if len(at)>3 else 0,type=x[1],hide='hide' in x,len=float(find(x,'length')[0][1])))
                else: walk(x)
    walk(sym); return out
