class P:
    def __init__(self):
        self.x = 0
        self.y = 0
def work(n):
    p = P()
    i = 0
    while i < n:
        p.x = p.x + i
        p.y = p.y + 1
        i = i + 1
    return p.x
print(work(2000000))
