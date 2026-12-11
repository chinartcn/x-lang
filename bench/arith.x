def work(n):
    s = 0
    i = 0
    while i < n:
        s = s + i * 2 - 1
        i = i + 1
    return s
print(work(3000000))
