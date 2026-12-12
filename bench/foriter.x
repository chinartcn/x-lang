def work(n):
    s = 0
    for x in [i * 2 for i in range(n)]:
        s = s + x
    return s
print(work(1000000))
