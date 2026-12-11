def work(n):
    s = 0
    i = 0
    while i < n:
        s = s + len(str(i))
        i = i + 1
    return s
print(work(500000))
